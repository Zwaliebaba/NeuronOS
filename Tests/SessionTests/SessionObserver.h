// Tests/SessionTests/SessionObserver.h
//
// Reads what two endpoints send each other, as nobody on the network can: it knows the randomness that the starters drew and
// their session keys, and does each handshake again from the starter's side. So a test can say what left a machine, and
// can put content of its own under a session's keys.
#pragma once

#include "CppUnitTest.h"
#include "Crypto/ChaCha20Poly1305.h"
#include "Crypto/Handshake.h"
#include "Encoding/Datagram.h"
#include "Encoding/SessionCertificate.h"
#include "Session/SessionIdentity.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::SessionTests
{

/// What an optional holds. A test that finds nothing there fails.
template <class Optional> [[nodiscard]] auto& Held(Optional&& _optional)
{
  if (!_optional.has_value())
  {
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::Fail(L"there is nothing here");
  }
  return *_optional;
}

class SessionObserver
{
public:
  using Bytes = std::vector<std::uint8_t>;
  using Random = std::array<std::uint8_t, Crypto::HANDSHAKE_RANDOM_BYTES>;

  /// Looks at a datagram as it leaves its machine. `_randoms` is all that the receiver ever drew for a handshake, and
  /// `_key` its session key: when it is a starter, a reply to it gives the session's keys away.
  void OnSent(const Encoding::Datagram& _datagram, const std::vector<Random>& _randoms, const Session::OwnSessionKey& _key)
  {
    const auto* reply = std::get_if<Encoding::ReplyDatagram>(&_datagram);
    if (reply == nullptr || m_keys.contains(reply->answererId))
    {
      return;
    }
    auto& pieces = m_replies[reply->answererId];
    pieces[reply->place.index] = Bytes(reply->piece.begin(), reply->piece.end());
    if (pieces.size() < reply->place.count)
    {
      return;
    }
    Bytes message;
    for (const auto& [index, piece] : pieces)
    {
      message.insert(message.end(), piece.begin(), piece.end());
    }
    m_replies.erase(reply->answererId);
    // The newest first: it is nearly always the one.
    for (std::size_t back = 1; back <= _randoms.size(); ++back)
    {
      if (Learn(*reply, message, _randoms[_randoms.size() - back], _key))
      {
        return;
      }
    }
  }

  /// What a sealed datagram holds, or nothing when its keys are not known or it is not authentic.
  [[nodiscard]] std::optional<Bytes> Open(const Encoding::SealedDatagram& _datagram) const
  {
    const auto key = m_keys.find(_datagram.receiverId);
    Bytes content(_datagram.sealed.size() - Crypto::AEAD_TAG_BYTES);
    if (key == m_keys.end() ||
        !Crypto::AeadOpen(key->second, NonceOf(_datagram.number), Encoding::SealedHeader(_datagram), _datagram.sealed, content))
    {
      return std::nullopt;
    }
    return content;
  }

  /// A datagram to the end with this ID, as the other end would send it.
  [[nodiscard]] Bytes Seal(Encoding::ConnectionId _receiverId, std::uint64_t _number, std::span<const std::uint8_t> _content) const
  {
    Bytes sealed(_content.size() + Crypto::AEAD_TAG_BYTES);
    const Encoding::SealedDatagram datagram{.receiverId = _receiverId, .keyPhase = 0, .number = _number, .sealed = sealed};
    static_cast<void>(Crypto::AeadSeal(m_keys.at(_receiverId), NonceOf(_number), Encoding::SealedHeader(datagram), _content, sealed));
    return Encoding::WriteDatagram(datagram).value_or(Bytes{});
  }

private:
  using Key = std::array<std::uint8_t, Crypto::AEAD_KEY_BYTES>;

  [[nodiscard]] static std::array<std::uint8_t, Crypto::AEAD_NONCE_BYTES> NonceOf(std::uint64_t _number)
  {
    std::array<std::uint8_t, Crypto::AEAD_NONCE_BYTES> nonce{};
    for (std::size_t index = 0; index < sizeof(_number); ++index)
    {
      nonce[4 + index] = static_cast<std::uint8_t>((_number >> (8 * index)) & 0xFFu);
    }
    return nonce;
  }

  [[nodiscard]] bool Learn(const Encoding::ReplyDatagram& _reply, std::span<const std::uint8_t> _message, const Random& _random,
                           const Session::OwnSessionKey& _key)
  {
    static constexpr std::array<std::uint8_t, 2> VERSION{2, 0};
    Crypto::Handshake handshake(Crypto::HandshakeRole::Starter, _key.privateKey, VERSION, _random);
    std::array<std::uint8_t, Crypto::HELLO_BYTES> hello{};
    Bytes payload(_message.size() - VERSION.size() - Crypto::REPLY_OVERHEAD_BYTES);
    // The keys don't depend on what the finish holds.
    std::array<std::uint8_t, Crypto::FINISH_OVERHEAD_BYTES> finish{};
    if (!handshake.WriteHello(hello) || !handshake.ReadReply(_message.subspan(VERSION.size()), payload) ||
        !handshake.WriteFinish({}, finish))
    {
      return false;
    }
    const auto keys = handshake.TakeKeys();
    if (!keys)
    {
      return false;
    }
    std::ranges::copy(keys->sendKey.View(), m_keys[_reply.answererId].begin());
    std::ranges::copy(keys->receiveKey.View(), m_keys[_reply.starterId].begin());
    return true;
  }

  std::map<Encoding::ConnectionId, std::map<std::uint8_t, Bytes>> m_replies; // by the answerer's ID, while pieces are missing
  std::map<Encoding::ConnectionId, Key> m_keys;                              // of what is sent to the end with this ID
};

} // namespace Neuron::SessionTests
