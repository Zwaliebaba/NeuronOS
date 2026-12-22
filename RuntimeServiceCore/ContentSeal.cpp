// RuntimeServiceCore/ContentSeal.cpp
#include "pch.h"
#include "RuntimeServiceCore/ContentSeal.h"

#include "Crypto/SecureWipe.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace Neuron::RuntimeServiceCore
{

namespace
{

/// The two uses of the keeping key, each in the place where an epoch's name stands for content. 32 bytes each.
constexpr std::string_view RECORDS_LABEL = "NeuronCore runtime kept values 1";
constexpr std::string_view REPLIES_LABEL = "NeuronCore served intent reply 1";
static_assert(RECORDS_LABEL.size() == Crypto::HASH256_BYTES && REPLIES_LABEL.size() == Crypto::HASH256_BYTES);

[[nodiscard]] Crypto::Hash256 LabelOf(std::string_view _label) noexcept
{
  Crypto::Hash256 label{};
  std::ranges::copy(_label, label.begin());
  return label;
}

[[nodiscard]] Crypto::WriterKey KeepingWriter(std::span<const std::uint8_t, Crypto::CONTENT_KEY_BYTES> _keepingKey,
                                              std::string_view _label) noexcept
{
  EpochKey key;
  std::ranges::copy(_keepingKey, key.Fill().begin());
  // No other device writes under this key, so the writer's place holds nothing.
  return Crypto::WriterKey{key, LabelOf(_label), Crypto::Hash256{}};
}

[[nodiscard]] std::vector<std::uint8_t> SealKept(const Crypto::WriterKey& _key, const Crypto::Hash256& _bound,
                                                 std::span<const std::uint8_t> _bytes) noexcept
{
  std::vector<std::uint8_t> sealed(KEPT_SEAL_BYTES + _bytes.size());
  sealed[0] = KEPT_FORM;
  if (!_key.Seal(_bound, _bytes, std::span{sealed}.subspan(1)))
  {
    return {}; // the sizes are right by construction; nothing is a record nobody opens
  }
  return sealed;
}

[[nodiscard]] std::optional<std::vector<std::uint8_t>> OpenKept(const Crypto::WriterKey& _key, const Crypto::Hash256& _bound,
                                                                std::span<const std::uint8_t> _sealed) noexcept
{
  if (_sealed.size() < KEPT_SEAL_BYTES || _sealed[0] != KEPT_FORM)
  {
    return std::nullopt;
  }
  std::vector<std::uint8_t> bytes(_sealed.size() - KEPT_SEAL_BYTES);
  if (!_key.Open(_bound, _sealed.subspan(1), bytes))
  {
    return std::nullopt;
  }
  return bytes;
}

} // namespace

std::optional<std::vector<std::uint8_t>> SealContent(const EpochKey& _key, const Crypto::Hash256& _epoch, const Crypto::Hash256& _writer,
                                                     std::span<const std::uint8_t> _content) noexcept
{
  if (_content.size() > CONTENT_BYTES_MAX)
  {
    return std::nullopt;
  }
  std::vector<std::uint8_t> formed;
  formed.reserve(_content.size() + 1);
  formed.push_back(CONTENT_FORM);
  formed.insert(formed.end(), _content.begin(), _content.end());
  const Crypto::WriterKey writer{_key, _epoch, _writer};
  const auto chunk = Encoding::SealChunk(writer, formed);
  Crypto::SecureWipe(formed.data(), formed.size());
  if (!chunk)
  {
    return std::nullopt;
  }
  auto bytes = Encoding::WriteChunk(*chunk);
  if (!bytes)
  {
    return std::nullopt;
  }
  return std::move(*bytes);
}

std::optional<std::vector<std::uint8_t>> OpenContent(const EpochKey& _key, const Crypto::Hash256& _epoch, const Crypto::Hash256& _writer,
                                                     std::span<const std::uint8_t> _chunk) noexcept
{
  const auto chunk = Encoding::ReadChunk(_chunk);
  if (!chunk)
  {
    return std::nullopt;
  }
  const Crypto::WriterKey writer{_key, _epoch, _writer};
  auto formed = Encoding::OpenChunk(writer, *chunk);
  if (!formed || formed->empty() || formed->front() != CONTENT_FORM)
  {
    return std::nullopt;
  }
  formed->erase(formed->begin());
  return formed;
}

const EpochKey* EpochKeys::Find(const Crypto::Hash256& _epoch) const noexcept
{
  const auto found = m_keys.find(_epoch);
  return found == m_keys.end() ? nullptr : &found->second;
}

void EpochKeys::Keep(const Crypto::Hash256& _epoch, std::span<const std::uint8_t, Crypto::CONTENT_KEY_BYTES> _key) noexcept
{
  if (!m_keys.contains(_epoch) && m_keys.size() >= EPOCH_KEYS_MAX)
  {
    // Whichever it is, it is asked for again when it is next needed.
    m_keys.erase(m_keys.begin());
  }
  std::ranges::copy(_key, m_keys[_epoch].Fill().begin());
}

KeepingSeal::KeepingSeal(std::span<const std::uint8_t, Crypto::CONTENT_KEY_BYTES> _keepingKey) noexcept
  : m_records(KeepingWriter(_keepingKey, RECORDS_LABEL)),
    m_replies(KeepingWriter(_keepingKey, REPLIES_LABEL))
{
}

std::vector<std::uint8_t> KeepingSeal::SealRecord(const Crypto::Hash256& _name, std::span<const std::uint8_t> _record) const noexcept
{
  return SealKept(m_records, _name, _record);
}

std::optional<std::vector<std::uint8_t>> KeepingSeal::OpenRecord(const Crypto::Hash256& _name,
                                                                 std::span<const std::uint8_t> _sealed) const noexcept
{
  return OpenKept(m_records, _name, _sealed);
}

std::vector<std::uint8_t> KeepingSeal::SealReply(const Crypto::Hash256& _intent, std::span<const std::uint8_t> _reply) const noexcept
{
  return SealKept(m_replies, _intent, _reply);
}

std::optional<std::vector<std::uint8_t>> KeepingSeal::OpenReply(const Crypto::Hash256& _intent,
                                                                std::span<const std::uint8_t> _sealed) const noexcept
{
  return OpenKept(m_replies, _intent, _sealed);
}

} // namespace Neuron::RuntimeServiceCore
