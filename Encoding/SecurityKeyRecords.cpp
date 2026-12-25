// Encoding/SecurityKeyRecords.cpp
//
// Not by way of Layout.h, whose writer gathers a record in a vector: see the header.
#include "pch.h"
#include "Encoding/SecurityKeyRecords.h"

#include <algorithm>

namespace Neuron::Encoding
{

namespace
{

using Crypto::SecurityKeyPurpose;

/// Writes fields one after another into bytes that are zero and have exactly the room for them.
class RoomWriter
{
public:
  explicit RoomWriter(std::span<std::uint8_t> _bytes) noexcept
    : m_rest(_bytes)
  {
  }

  void Number(std::size_t _value, std::size_t _byteCount) noexcept
  {
    for (std::size_t index = 0; index < _byteCount; ++index)
    {
      m_rest[index] = static_cast<std::uint8_t>((_value >> (8 * index)) & 0xFFu);
    }
    m_rest = m_rest.subspan(_byteCount);
  }

  /// `_bytes` at the front of room for `_roomBytes`, which is not less.
  void Bytes(std::span<const std::uint8_t> _bytes, std::size_t _roomBytes) noexcept
  {
    std::ranges::copy(_bytes, m_rest.begin());
    m_rest = m_rest.subspan(_roomBytes);
  }

private:
  std::span<std::uint8_t> m_rest;
};

/// Reads them back. The bytes were found to be exactly as many as the record has.
class RoomReader
{
public:
  explicit RoomReader(std::span<const std::uint8_t> _bytes) noexcept
    : m_rest(_bytes)
  {
  }

  [[nodiscard]] std::size_t Number(std::size_t _byteCount) noexcept
  {
    std::size_t value = 0;
    for (std::size_t index = _byteCount; index-- > 0;)
    {
      value = (value << 8u) | m_rest[index];
    }
    m_rest = m_rest.subspan(_byteCount);
    return value;
  }

  /// The first `_byteCount` bytes of the room. A size beyond the room, or something behind the bytes, marks the reader.
  [[nodiscard]] std::span<const std::uint8_t> Bytes(std::size_t _byteCount, std::size_t _roomBytes) noexcept
  {
    const std::span<const std::uint8_t> room = m_rest.first(_roomBytes);
    m_rest = m_rest.subspan(_roomBytes);
    if (_byteCount > _roomBytes || std::ranges::any_of(room.subspan(_byteCount), [](std::uint8_t _byte) { return _byte != 0; }))
    {
      m_hasFailed = true;
      return {};
    }
    return room.first(_byteCount);
  }

  [[nodiscard]] bool HasFailed() const noexcept
  {
    return m_hasFailed;
  }

private:
  std::span<const std::uint8_t> m_rest;
  bool m_hasFailed = false;
};

bool IsAllowed(const SecurityKeyAsk& _ask) noexcept
{
  if (_ask.credentialCount > _ask.credentials.size() || Crypto::NameOf(_ask.purpose).empty())
  {
    return false;
  }
  const std::span<const std::span<const std::uint8_t>> named = std::span(_ask.credentials).first(_ask.credentialCount);
  if (!std::ranges::all_of(named,
                           [](std::span<const std::uint8_t> _id) { return !_id.empty() && _id.size() <= Crypto::CREDENTIAL_ID_BYTES_MAX; }))
  {
    return false;
  }
  const bool isFreshThere = _ask.fresh != std::array<std::uint8_t, Crypto::SECRET_FRESH_BYTES>{};
  switch (_ask.kind)
  {
  case SecurityKeyAskKind::MakeCredential:
    return _ask.isPinRequired && !isFreshThere;
  case SecurityKeyAskKind::Sign:
    return _ask.purpose == SecurityKeyPurpose::Signing && !isFreshThere && (_ask.isPinRequired || !named.empty());
  case SecurityKeyAskKind::GiveSecret:
    return _ask.purpose != SecurityKeyPurpose::Signing && _ask.isPinRequired && isFreshThere && !named.empty();
  }
  return false;
}

bool IsAllowed(const SecurityKeyAnswer& _answer) noexcept
{
  const auto number = static_cast<std::uint8_t>(_answer.outcome);
  if (number < static_cast<std::uint8_t>(SecurityKeyOutcome::Answered) || number > static_cast<std::uint8_t>(SecurityKeyOutcome::KeyFull))
  {
    return false;
  }
  if (_answer.outcome != SecurityKeyOutcome::Answered)
  {
    return _answer.credential.empty() && _answer.authenticatorData.empty() && _answer.signatureInDer.empty() && _answer.secret.empty();
  }
  return !_answer.authenticatorData.empty() && _answer.authenticatorData.size() <= Crypto::AUTHENTICATOR_DATA_BYTES_MAX &&
         _answer.credential.size() <= Crypto::CREDENTIAL_ID_BYTES_MAX && _answer.signatureInDer.size() <= SECURITY_KEY_DER_BYTES_MAX &&
         _answer.credential.empty() == _answer.signatureInDer.empty() &&
         (_answer.secret.empty() || (_answer.secret.size() == SECURITY_KEY_SECRET_BYTES && !_answer.signatureInDer.empty()));
}

} // namespace

bool WriteSecurityKeyAsk(const SecurityKeyAsk& _ask, std::span<std::uint8_t, SECURITY_KEY_ASK_BYTES> _outBytes) noexcept
{
  std::ranges::fill(_outBytes, std::uint8_t{0});
  if (!IsAllowed(_ask))
  {
    return false;
  }
  RoomWriter writer(_outBytes);
  writer.Number(SECURITY_KEY_ASK_VERSION, 2);
  writer.Number(static_cast<std::uint8_t>(_ask.kind), 1);
  writer.Number(static_cast<std::uint8_t>(_ask.purpose), 1);
  writer.Number(_ask.isPinRequired ? 1 : 0, 1);
  writer.Bytes(_ask.subject, _ask.subject.size());
  writer.Bytes(_ask.fresh, _ask.fresh.size());
  writer.Number(_ask.credentialCount, 1);
  for (const std::span<const std::uint8_t> credential : std::span(_ask.credentials).first(_ask.credentialCount))
  {
    writer.Number(credential.size(), 1);
    writer.Bytes(credential, Crypto::CREDENTIAL_ID_BYTES_MAX);
  }
  return true;
}

std::optional<SecurityKeyAsk> ReadSecurityKeyAsk(std::span<const std::uint8_t> _bytes) noexcept
{
  if (_bytes.size() != SECURITY_KEY_ASK_BYTES)
  {
    return std::nullopt;
  }
  RoomReader reader(_bytes);
  SecurityKeyAsk ask;
  const std::size_t version = reader.Number(2);
  ask.kind = static_cast<SecurityKeyAskKind>(reader.Number(1));
  ask.purpose = static_cast<SecurityKeyPurpose>(reader.Number(1));
  const std::size_t pin = reader.Number(1);
  ask.isPinRequired = pin == 1;
  std::ranges::copy(reader.Bytes(ask.subject.size(), ask.subject.size()), ask.subject.begin());
  std::ranges::copy(reader.Bytes(ask.fresh.size(), ask.fresh.size()), ask.fresh.begin());
  ask.credentialCount = reader.Number(1);
  for (std::size_t index = 0; index < ask.credentials.size(); ++index)
  {
    const std::size_t byteCount = reader.Number(1);
    ask.credentials[index] = reader.Bytes(byteCount, Crypto::CREDENTIAL_ID_BYTES_MAX);
    // Behind the last one there is nothing.
    if (index >= ask.credentialCount && byteCount != 0)
    {
      return std::nullopt;
    }
  }
  if (version != SECURITY_KEY_ASK_VERSION || pin > 1 || reader.HasFailed() || !IsAllowed(ask))
  {
    return std::nullopt;
  }
  return ask;
}

bool WriteSecurityKeyAnswer(const SecurityKeyAnswer& _answer, std::span<std::uint8_t, SECURITY_KEY_ANSWER_BYTES> _outBytes) noexcept
{
  std::ranges::fill(_outBytes, std::uint8_t{0});
  if (!IsAllowed(_answer))
  {
    return false;
  }
  RoomWriter writer(_outBytes);
  writer.Number(SECURITY_KEY_ANSWER_VERSION, 2);
  writer.Number(static_cast<std::uint8_t>(_answer.outcome), 1);
  writer.Number(_answer.credential.size(), 1);
  writer.Bytes(_answer.credential, Crypto::CREDENTIAL_ID_BYTES_MAX);
  writer.Number(_answer.authenticatorData.size(), 2);
  writer.Bytes(_answer.authenticatorData, Crypto::AUTHENTICATOR_DATA_BYTES_MAX);
  writer.Number(_answer.signatureInDer.size(), 1);
  writer.Bytes(_answer.signatureInDer, SECURITY_KEY_DER_BYTES_MAX);
  writer.Number(_answer.secret.size(), 1);
  writer.Bytes(_answer.secret, SECURITY_KEY_SECRET_BYTES);
  return true;
}

std::optional<SecurityKeyAnswer> ReadSecurityKeyAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  if (_bytes.size() != SECURITY_KEY_ANSWER_BYTES)
  {
    return std::nullopt;
  }
  RoomReader reader(_bytes);
  SecurityKeyAnswer answer;
  const std::size_t version = reader.Number(2);
  answer.outcome = static_cast<SecurityKeyOutcome>(reader.Number(1));
  const auto takeSized = [&reader](std::size_t _sizeBytes, std::size_t _roomBytes)
  {
    const std::size_t byteCount = reader.Number(_sizeBytes);
    return reader.Bytes(byteCount, _roomBytes);
  };
  answer.credential = takeSized(1, Crypto::CREDENTIAL_ID_BYTES_MAX);
  answer.authenticatorData = takeSized(2, Crypto::AUTHENTICATOR_DATA_BYTES_MAX);
  answer.signatureInDer = takeSized(1, SECURITY_KEY_DER_BYTES_MAX);
  answer.secret = takeSized(1, SECURITY_KEY_SECRET_BYTES);
  if (version != SECURITY_KEY_ANSWER_VERSION || reader.HasFailed() || !IsAllowed(answer))
  {
    return std::nullopt;
  }
  return answer;
}

} // namespace Neuron::Encoding
