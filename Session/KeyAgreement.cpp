// Session/KeyAgreement.cpp
#include "pch.h"
#include "Session/KeyAgreement.h"
#include "Encoding/SessionCertificate.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace Neuron::Session
{
namespace
{

using Encoding::SESSION_HANDSHAKE_VERSION_BYTES;

constexpr std::array<std::uint8_t, SESSION_HANDSHAKE_VERSION_BYTES> VERSION{
  static_cast<std::uint8_t>(Encoding::SESSION_HANDSHAKE_VERSION & 0xFFu),
  static_cast<std::uint8_t>(Encoding::SESSION_HANDSHAKE_VERSION >> 8u)};

/// A message with its version written, and room for the rest.
[[nodiscard]] std::vector<std::uint8_t> MessageOf(std::size_t _byteCount) noexcept
{
  std::vector<std::uint8_t> message(SESSION_HANDSHAKE_VERSION_BYTES + _byteCount);
  std::ranges::copy(VERSION, message.begin());
  return message;
}

/// What follows the version, or nothing when it is another one or fewer than `_minBytes` follow it.
[[nodiscard]] std::optional<std::span<const std::uint8_t>> AfterVersion(std::span<const std::uint8_t> _message,
                                                                        std::size_t _minBytes) noexcept
{
  if (_message.size() < SESSION_HANDSHAKE_VERSION_BYTES + _minBytes ||
      !std::ranges::equal(_message.first(SESSION_HANDSHAKE_VERSION_BYTES), VERSION))
  {
    return std::nullopt;
  }
  return _message.subspan(SESSION_HANDSHAKE_VERSION_BYTES);
}

} // namespace

KeyAgreement::KeyAgreement(SessionIdentity& _identity, std::shared_ptr<const OwnSessionKey>&& _ownKey, Encoding::ConnectionId _starterId,
                           Encoding::ConnectionId _answererId) noexcept
  : m_identity(_identity),
    m_ownKey(std::move(_ownKey)),
    m_starterId(_starterId),
    m_answererId(_answererId)
{
}

std::unique_ptr<KeyAgreement> KeyAgreement::Make(SessionIdentity& _identity, Randomness& _randomness, Crypto::HandshakeRole _role,
                                                 std::span<const std::uint8_t> _hello, Encoding::ConnectionId _starterId,
                                                 Encoding::ConnectionId _answererId) noexcept
{
  std::shared_ptr<const OwnSessionKey> ownKey = _identity.OwnKey();
  if (ownKey == nullptr)
  {
    return nullptr;
  }
  auto agreement = std::make_unique<KeyAgreement>(_identity, std::move(ownKey), _starterId, _answererId);
  Crypto::SecretBytes<Crypto::HANDSHAKE_RANDOM_BYTES> random;
  return _randomness.Fill(random.Fill()) && agreement->Begin(_role, random, _hello) ? std::move(agreement) : nullptr;
}

std::unique_ptr<KeyAgreement> KeyAgreement::Start(SessionIdentity& _identity, Randomness& _randomness,
                                                  Encoding::ConnectionId _starterId) noexcept
{
  return Make(_identity, _randomness, Crypto::HandshakeRole::Starter, {}, _starterId, 0);
}

std::unique_ptr<KeyAgreement> KeyAgreement::Answer(SessionIdentity& _identity, Randomness& _randomness,
                                                   std::span<const std::uint8_t> _hello, Encoding::ConnectionId _starterId,
                                                   Encoding::ConnectionId _answererId) noexcept
{
  const auto hello = AfterVersion(_hello, Crypto::HELLO_BYTES);
  if (!hello || hello->size() != Crypto::HELLO_BYTES)
  {
    return nullptr;
  }
  return Make(_identity, _randomness, Crypto::HandshakeRole::Answerer, *hello, _starterId, _answererId);
}

const std::vector<std::uint8_t>& KeyAgreement::Message() const noexcept
{
  return m_message;
}

bool KeyAgreement::IsOver() const noexcept
{
  return m_handshake == nullptr;
}

bool KeyAgreement::Begin(Crypto::HandshakeRole _role, const Crypto::SecretBytes<Crypto::HANDSHAKE_RANDOM_BYTES>& _random,
                         std::span<const std::uint8_t> _hello) noexcept
{
  m_handshake = std::make_unique<Crypto::Handshake>(_role, m_ownKey->privateKey, VERSION, _random.View());
  if (_role == Crypto::HandshakeRole::Starter)
  {
    m_message = MessageOf(Crypto::HELLO_BYTES);
    return m_handshake->WriteHello(std::span(m_message).subspan(SESSION_HANDSHAKE_VERSION_BYTES).first<Crypto::HELLO_BYTES>());
  }
  const std::vector<std::uint8_t> introduction = OwnIntroduction();
  m_message = MessageOf(Crypto::REPLY_OVERHEAD_BYTES + introduction.size());
  return !introduction.empty() && m_handshake->ReadHello(_hello.first<Crypto::HELLO_BYTES>()) &&
         m_handshake->WriteReply(introduction, std::span(m_message).subspan(SESSION_HANDSHAKE_VERSION_BYTES));
}

std::optional<Agreed> KeyAgreement::TakeReply(std::span<const std::uint8_t> _reply, Encoding::ConnectionId _answererId,
                                              const PeerName& _askedFor, std::optional<PeerName>& _outAnother) noexcept
{
  _outAnother.reset();
  const auto reply = AfterVersion(_reply, Crypto::REPLY_OVERHEAD_BYTES);
  if (!reply || IsOver())
  {
    return std::nullopt;
  }
  m_answererId = _answererId;
  // On a copy, so that the next reply finds the handshake as it was. Whoever saw the hello can answer it, and that must
  // not keep the machine that was asked for from doing so.
  Crypto::Handshake attempt(*m_handshake);
  std::vector<std::uint8_t> theirs(reply->size() - Crypto::REPLY_OVERHEAD_BYTES);
  if (!attempt.ReadReply(*reply, theirs))
  {
    return std::nullopt;
  }
  const std::vector<std::uint8_t> ours = OwnIntroduction();
  std::optional<Shown> shown = ShownBy(&_askedFor, attempt, theirs);
  if (!shown || shown->peer != _askedFor || ours.empty())
  {
    if (shown && shown->peer != _askedFor)
    {
      _outAnother = shown->peer;
    }
    return std::nullopt;
  }
  m_handshake.reset(); // one finish is written, and no other
  std::vector<std::uint8_t> finish = MessageOf(Crypto::FINISH_OVERHEAD_BYTES + ours.size());
  if (!attempt.WriteFinish(ours, std::span(finish).subspan(SESSION_HANDSHAKE_VERSION_BYTES)))
  {
    return std::nullopt;
  }
  std::optional<Crypto::SessionKeys> keys = attempt.TakeKeys();
  if (!keys)
  {
    return std::nullopt;
  }
  return Agreed{.peer = _askedFor, .proof = std::move(shown->proof), .keys = *std::move(keys), .finish = std::move(finish)};
}

std::optional<Agreed> KeyAgreement::TakeFinish(std::span<const std::uint8_t> _finish) noexcept
{
  const auto finish = AfterVersion(_finish, Crypto::FINISH_OVERHEAD_BYTES);
  if (!finish || IsOver())
  {
    return std::nullopt;
  }
  // On a copy here too: anybody can send bytes that are no finish, and the real one may be right behind them.
  Crypto::Handshake attempt(*m_handshake);
  std::vector<std::uint8_t> theirs(finish->size() - Crypto::FINISH_OVERHEAD_BYTES);
  if (!attempt.ReadFinish(*finish, theirs))
  {
    return std::nullopt;
  }
  // The starter wrote this one, and nobody else can have. If it shows nothing, no other will.
  m_handshake.reset();
  std::optional<Shown> shown = ShownBy(nullptr, attempt, theirs);
  std::optional<Crypto::SessionKeys> keys = attempt.TakeKeys();
  if (!shown || !keys)
  {
    return std::nullopt;
  }
  return Agreed{.peer = shown->peer, .proof = std::move(shown->proof), .keys = *std::move(keys), .finish = {}};
}

std::vector<std::uint8_t> KeyAgreement::OwnIntroduction() const noexcept
{
  return Encoding::WriteSessionIntroduction({.starterId = m_starterId, .answererId = m_answererId, .proof = m_ownKey->proof})
    .value_or(std::vector<std::uint8_t>{});
}

std::optional<KeyAgreement::Shown> KeyAgreement::ShownBy(const PeerName* _dialled, const Crypto::Handshake& _handshake,
                                                         std::span<const std::uint8_t> _introduction) const noexcept
{
  auto introduction = Encoding::ReadSessionIntroduction(_introduction);
  const std::optional<Crypto::SessionPublicKey> key = _handshake.PeerKey();
  if (!introduction || !key || introduction->starterId != m_starterId || introduction->answererId != m_answererId)
  {
    return std::nullopt;
  }
  const std::optional<PeerName> peer = _dialled != nullptr ? m_identity.AnswererOf(*_dialled, *key, introduction->proof)
                                                           : m_identity.OwnerOf(HandshakeRole::Answerer, *key, introduction->proof);
  if (!peer)
  {
    return std::nullopt;
  }
  return Shown{.peer = *peer, .proof = std::move(introduction->proof)};
}

} // namespace Neuron::Session
