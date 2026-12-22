// Encoding/Manifest.cpp
#include "pch.h"
#include "Encoding/Manifest.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ManifestChunk>& _chunk) noexcept
{
  DescribeName(_archive, _chunk.address);
  DescribeName(_archive, _chunk.epoch);
  DescribeName(_archive, _chunk.writer);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Manifest>& _manifest) noexcept
{
  DescribeName(_archive, _manifest.object);
  DescribeName(_archive, _manifest.device);
  _archive.U64(_manifest.number);
  _archive.Require(_manifest.number != 0, EncodingFault::BadLink);
  _archive.U32(_manifest.objectType);
  _archive.Require(_manifest.objectType != 0, EncodingFault::UnknownNumber);
  _archive.U32(_manifest.contentVersion);
  _archive.Require(_manifest.contentVersion != 0, EncodingFault::UnknownNumber);
  _archive.List(_manifest.chunks, 0, MANIFEST_CHUNKS_MAX, [&_archive](auto& _chunk) { Describe(_archive, _chunk); });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteManifest(const Manifest& _manifest) noexcept
{
  return WriteRecord(_manifest, MANIFEST_VERSION, MANIFEST_BYTES_MAX);
}

std::expected<Manifest, EncodingFault> ReadManifest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<Manifest>(_bytes, MANIFEST_VERSION, MANIFEST_BYTES_MAX);
}

} // namespace Neuron::Encoding
