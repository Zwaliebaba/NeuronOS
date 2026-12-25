// AppPackage/AppPublication.cpp
#include "pch.h"
#include "AppPackage/AppPublication.h"
#include "Crypto/HashKind.h"
#include "Crypto/Signature.h"
#include "Encoding/Keys.h"

#include <algorithm>
#include <utility>

namespace Neuron::AppPackage
{

namespace
{

[[nodiscard]] PublicationFault FaultOf(Encoding::EncodingFault _fault) noexcept
{
  return _fault == Encoding::EncodingFault::UnsupportedVersion ? PublicationFault::UnsupportedVersion : PublicationFault::Unreadable;
}

/// Whether the group named `_publisher` signed `_manifest`: every key of it, over the manifest's name.
[[nodiscard]] std::optional<PublicationFault> CheckPublisher(const Crypto::Hash256& _publisher, std::span<const std::uint8_t> _manifest,
                                                             const Encoding::PublisherSignature& _signature) noexcept
{
  const auto name = Encoding::NameOf(_signature.keys);
  const auto record = Encoding::ReadSignatureRecord(_signature.signatures);
  if (!name || !record)
  {
    return PublicationFault::PublisherUnsigned;
  }
  const Crypto::Hash256 subject = Crypto::HashOf(Crypto::HashKind::AppManifest, _manifest);
  const auto group = std::ranges::find(record->groups, _publisher, &Encoding::GroupSignature::keyGroup);
  if (*name != _publisher || record->subject != subject || group == record->groups.end() ||
      group->signatures.size() != _signature.keys.keys.size())
  {
    return PublicationFault::PublisherUnsigned;
  }
  std::optional<PublicationFault> fault;
  for (std::size_t index = 0; index < group->signatures.size(); ++index)
  {
    const Encoding::PublicKey& key = _signature.keys.keys[index];
    const Encoding::Signature& signature = group->signatures[index];
    switch (Crypto::VerifySignature({static_cast<Crypto::SignatureAlgorithm>(key.algorithm), key.bytes}, subject,
                                    {static_cast<Crypto::SignatureAlgorithm>(signature.algorithm), signature.bytes}))
    {
    case Crypto::SignatureFault::None:
      break;
    case Crypto::SignatureFault::UnsupportedAlgorithm:
      // Another key of the group may still say no, and a no is final.
      fault = PublicationFault::UnsupportedVersion;
      break;
    case Crypto::SignatureFault::Refused:
      return PublicationFault::PublisherUnsigned;
    }
  }
  return fault;
}

[[nodiscard]] std::expected<CheckedPublication, PublicationFault> Check(const Encoding::AppPublication& _publication,
                                                                        std::size_t& _outChunkCount) noexcept
{
  auto manifest = Encoding::ReadAppManifest(_publication.manifest);
  if (!manifest)
  {
    return std::unexpected(FaultOf(manifest.error()));
  }
  if (manifest->publisher.has_value() != _publication.publisher.has_value())
  {
    return std::unexpected(PublicationFault::PublisherUnsigned);
  }
  if (manifest->publisher && _publication.publisher)
  {
    if (const auto fault = CheckPublisher(manifest->publisher->keys, _publication.manifest, *_publication.publisher))
    {
      return std::unexpected(*fault);
    }
  }

  CheckedPublication checked{.manifest = std::move(*manifest), .builds = {}};
  std::size_t nextChunk = 1;
  for (std::size_t index = 0; index < checked.manifest.components.size(); ++index)
  {
    for (const Encoding::ComponentBuild& build : checked.manifest.components[index].builds)
    {
      if (checked.builds.size() == _publication.buildSizes.size())
      {
        return std::unexpected(PublicationFault::Unreadable);
      }
      const std::uint64_t byteCount = _publication.buildSizes[checked.builds.size()];
      // A size has a ceiling, and there are few builds, so nothing here comes near the end of its number.
      const auto chunkCount = static_cast<std::size_t>((byteCount + Encoding::APP_PIECE_BYTES - 1) / Encoding::APP_PIECE_BYTES);
      checked.builds.push_back({.build = build,
                                .componentIndex = static_cast<std::uint32_t>(index),
                                .firstChunk = nextChunk,
                                .chunkCount = chunkCount,
                                .byteCount = byteCount});
      nextChunk += chunkCount;
    }
  }
  if (checked.builds.size() != _publication.buildSizes.size())
  {
    return std::unexpected(PublicationFault::Unreadable);
  }
  _outChunkCount = nextChunk;
  return checked;
}

} // namespace

std::expected<ReadManifest, PublicationFault> ReadPublication(std::span<const std::uint8_t> _content) noexcept
{
  auto publication = Encoding::ReadAppPublication(_content);
  if (!publication)
  {
    return std::unexpected(FaultOf(publication.error()));
  }
  std::size_t chunkCount = 0;
  auto checked = Check(*publication, chunkCount);
  if (!checked)
  {
    return std::unexpected(checked.error());
  }
  return ReadManifest{.publication = std::move(*checked), .manifest = std::move(publication->manifest), .chunkCount = chunkCount};
}

std::expected<CheckedPublication, PublicationFault> ReadPublication(std::span<const std::uint8_t> _content,
                                                                    std::size_t _chunkCount) noexcept
{
  auto read = ReadPublication(_content);
  if (!read)
  {
    return std::unexpected(read.error());
  }
  if (read->chunkCount != _chunkCount)
  {
    return std::unexpected(PublicationFault::Unreadable);
  }
  return std::move(read->publication);
}

std::vector<std::span<const std::uint8_t>> PiecesOf(std::span<const std::uint8_t> _build) noexcept
{
  std::vector<std::span<const std::uint8_t>> pieces;
  for (std::size_t offset = 0; offset < _build.size(); offset += Encoding::APP_PIECE_BYTES)
  {
    pieces.push_back(_build.subspan(offset, std::min(Encoding::APP_PIECE_BYTES, _build.size() - offset)));
  }
  return pieces;
}

std::expected<std::vector<std::vector<std::uint8_t>>, PublicationFault>
ComposePublication(const Encoding::AppManifest& _manifest, const std::optional<Encoding::PublisherSignature>& _publisher,
                   std::span<const std::span<const std::uint8_t>> _builds) noexcept
{
  auto manifest = Encoding::WriteAppManifest(_manifest);
  if (!manifest)
  {
    return std::unexpected(PublicationFault::Unreadable);
  }
  Encoding::AppPublication publication{.manifest = std::move(*manifest), .publisher = _publisher, .buildSizes = {}};
  std::vector<std::vector<std::uint8_t>> contents(1);
  for (const std::span<const std::uint8_t> build : _builds)
  {
    publication.buildSizes.push_back(build.size());
    for (const std::span<const std::uint8_t> piece : PiecesOf(build))
    {
      contents.emplace_back(piece.begin(), piece.end());
    }
  }
  auto written = Encoding::WriteAppPublication(publication);
  if (!written)
  {
    return std::unexpected(PublicationFault::Unreadable);
  }
  std::size_t chunkCount = 0;
  const auto checked = Check(publication, chunkCount);
  if (!checked)
  {
    return std::unexpected(checked.error());
  }
  for (std::size_t index = 0; index < checked->builds.size(); ++index)
  {
    if (Crypto::HashOf(Crypto::HashKind::Component, _builds[index]) != checked->builds[index].build.component)
    {
      return std::unexpected(PublicationFault::BuildDiffers);
    }
  }
  contents.front() = std::move(*written);
  return contents;
}

} // namespace Neuron::AppPackage
