// Encoding/Keys.cpp
#include "pch.h"
#include "Encoding/Keys.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{
namespace
{

/// A group's own bytes. Every record that holds one has a ceiling of its own.
constexpr std::size_t KEY_GROUP_BYTES_MAX = std::size_t{4} + KEY_GROUP_KEYS_MAX * (std::size_t{8} + PUBLIC_KEY_BYTES_MAX);

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SignatureRecord>& _record) noexcept
{
  DescribeName(_archive, _record.subject);
  Crypto::Hash256 previousGroup{};
  _archive.List(_record.groups, 1, SIGNING_GROUPS_MAX,
                [&_archive, &previousGroup](auto& _group)
                {
                  DescribeName(_archive, _group.keyGroup);
                  _archive.Require(previousGroup < _group.keyGroup, EncodingFault::NotInOrder);
                  previousGroup = _group.keyGroup;
                  std::uint32_t previousAlgorithm = 0;
                  _archive.List(_group.signatures, 1, KEY_GROUP_KEYS_MAX,
                                [&_archive, &previousAlgorithm](auto& _signature)
                                {
                                  DescribeAlgorithm(_archive, _signature.algorithm, previousAlgorithm);
                                  _archive.Bytes(_signature.bytes, 1, SIGNATURE_BYTES_MAX);
                                });
                });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSignatureRecord(const SignatureRecord& _record) noexcept
{
  return WriteRecord(_record, SIGNATURE_RECORD_VERSION, SIGNATURE_RECORD_BYTES_MAX);
}

std::expected<SignatureRecord, EncodingFault> ReadSignatureRecord(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<SignatureRecord>(_bytes, SIGNATURE_RECORD_VERSION, SIGNATURE_RECORD_BYTES_MAX);
}

std::expected<Crypto::Hash256, EncodingFault> NameOf(const KeyGroup& _group) noexcept
{
  LayoutWriter writer(KEY_GROUP_BYTES_MAX);
  Describe(writer, _group);
  const auto bytes = writer.Finish();
  if (!bytes)
  {
    return std::unexpected(bytes.error());
  }
  return Crypto::HashOf(Crypto::HashKind::KeyGroup, *bytes);
}

} // namespace Neuron::Encoding
