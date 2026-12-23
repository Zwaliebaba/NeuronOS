// Encoding/EpochRecord.cpp
#include "pch.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

namespace
{

/// The kind of the record a wrap is in, and everything the record says before its wraps, its version included.
template <class Head> struct WrapContext
{
  Crypto::HashKind recordKind;
  std::uint16_t recordVersion;
  const Head& head;
};

template <class Head> [[nodiscard]] std::expected<Crypto::Hash256, EncodingFault> HashContext(const WrapContext<Head>& _context) noexcept
{
  LayoutWriter writer(EPOCH_RECORD_BYTES_MAX);
  writer.U32(static_cast<std::uint32_t>(_context.recordKind));
  DescribeVersion(writer, _context.recordVersion);
  Describe(writer, _context.head);
  return writer.Finish().transform([](const std::vector<std::uint8_t>& _bytes)
                                   { return Crypto::HashOf(Crypto::HashKind::WrapContext, _bytes); });
}

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<WrappedKey>& _wrap) noexcept
{
  DescribeName(_archive, _wrap.keyGroup);
  _archive.U32(_wrap.algorithm);
  _archive.Require(_wrap.algorithm != 0, EncodingFault::UnknownNumber);
  _archive.Bytes(_wrap.bytes, 1, WRAPPED_KEY_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EpochHead>& _head) noexcept
{
  DescribeName(_archive, _head.object);
  Describe(_archive, _head.signer);
  Describe(_archive, _head.place);
  // More names than any other position may hold: every withdrawal in force can be among them (ADR-072).
  DescribeNames(_archive, _head.position, 0, EPOCH_POSITION_EVENTS_MAX);
  _archive.Require(!std::ranges::binary_search(_head.position, _head.signer.device), EncodingFault::Contradiction);
  DescribeNames(_archive, _head.hostingDecisions, 0, EPOCH_HOSTING_DECISIONS_MAX);
  DescribeName(_archive, _head.keyCommitment);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EpochRecord>& _record) noexcept
{
  Describe(_archive, _record.head);
  Describe(_archive, _record.recovery);
  Crypto::Hash256 previous{};
  _archive.List(_record.readers, 1, EPOCH_READERS_MAX,
                [&_archive, &previous, &_record](auto& _reader)
                {
                  Describe(_archive, _reader);
                  _archive.Require(previous < _reader.keyGroup, EncodingFault::NotInOrder);
                  // No device holds the recovery key.
                  _archive.Require(_reader.keyGroup != _record.recovery.keyGroup, EncodingFault::Contradiction);
                  previous = _reader.keyGroup;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeyGrantHead>& _head) noexcept
{
  DescribeName(_archive, _head.epoch);
  Describe(_archive, _head.signer);
  Describe(_archive, _head.place);
  DescribeLogPosition(_archive, _head.position, _head.signer.device);
  _archive.Optional(_head.hostingDecision, [&_archive](auto& _decision) { DescribeName(_archive, _decision); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeyGrant>& _grant) noexcept
{
  Describe(_archive, _grant.head);
  Describe(_archive, _grant.reader);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteEpochRecord(const EpochRecord& _record) noexcept
{
  return WriteRecord(_record, EPOCH_RECORD_VERSION, EPOCH_RECORD_BYTES_MAX);
}

std::expected<EpochRecord, EncodingFault> ReadEpochRecord(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<EpochRecord>(_bytes, EPOCH_RECORD_VERSION, EPOCH_RECORD_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteKeyGrant(const KeyGrant& _grant) noexcept
{
  return WriteRecord(_grant, KEY_GRANT_VERSION, KEY_GRANT_BYTES_MAX);
}

std::expected<KeyGrant, EncodingFault> ReadKeyGrant(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<KeyGrant>(_bytes, KEY_GRANT_VERSION, KEY_GRANT_BYTES_MAX);
}

std::expected<Crypto::Hash256, EncodingFault> WrapContextOf(const EpochHead& _head) noexcept
{
  return HashContext(WrapContext<EpochHead>{Crypto::HashKind::EpochRecord, EPOCH_RECORD_VERSION, _head});
}

std::expected<Crypto::Hash256, EncodingFault> WrapContextOf(const KeyGrantHead& _head) noexcept
{
  return HashContext(WrapContext<KeyGrantHead>{Crypto::HashKind::KeyGrant, KEY_GRANT_VERSION, _head});
}

} // namespace Neuron::Encoding
