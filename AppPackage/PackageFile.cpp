// AppPackage/PackageFile.cpp
#include "pch.h"
#include "AppPackage/PackageFile.h"

#include "CoreLibrary/ByteReader.h"
#include "CoreLibrary/LittleEndian.h"
#include "Crypto/HashKind.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <utility>

namespace Neuron::AppPackage
{

namespace
{

constexpr std::size_t PACKAGE_HEADER_BYTES = 8;

} // namespace

std::expected<Package, PublicationFault> ReadPackage(std::span<const std::uint8_t> _bytes) noexcept
{
  CoreLibrary::ByteReader reader(_bytes);
  std::uint32_t mark = 0;
  std::uint32_t publicationBytes = 0;
  std::span<const std::uint8_t> publication;
  if (_bytes.size() > PACKAGE_BYTES_MAX || !reader.ReadU32(mark) || mark != PACKAGE_MARK || !reader.ReadU32(publicationBytes) ||
      !reader.ReadBytes(publicationBytes, publication))
  {
    return std::unexpected(PublicationFault::Unreadable);
  }
  auto checked = ReadPublication(publication);
  if (!checked)
  {
    return std::unexpected(checked.error());
  }

  Package package{.publication = publication, .checked = std::move(checked->publication), .builds = {}};
  package.number = Crypto::HashOf(Crypto::HashKind::AppManifest, checked->manifest);
  package.builds.reserve(package.checked.builds.size());
  for (const BuildPlace& place : package.checked.builds)
  {
    std::span<const std::uint8_t> build;
    if (place.byteCount > reader.RemainingBytes() || !reader.ReadBytes(static_cast<std::size_t>(place.byteCount), build))
    {
      return std::unexpected(PublicationFault::Unreadable);
    }
    package.builds.push_back(build);
  }
  if (reader.RemainingBytes() != 0)
  {
    return std::unexpected(PublicationFault::Unreadable);
  }
  for (std::size_t index = 0; index < package.builds.size(); ++index)
  {
    if (Crypto::HashOf(Crypto::HashKind::Component, package.builds[index]) != package.checked.builds[index].build.component)
    {
      return std::unexpected(PublicationFault::BuildDiffers);
    }
  }
  return package;
}

std::expected<std::vector<std::uint8_t>, PublicationFault> WritePackage(const Encoding::AppManifest& _manifest,
                                                                        const std::optional<Encoding::PublisherSignature>& _publisher,
                                                                        std::span<const std::span<const std::uint8_t>> _builds) noexcept
{
  const auto chunks = ComposePublication(_manifest, _publisher, _builds);
  if (!chunks)
  {
    return std::unexpected(chunks.error());
  }
  std::vector<std::uint8_t> bytes = PackageOf(*chunks);
  if (bytes.size() > PACKAGE_BYTES_MAX)
  {
    return std::unexpected(PublicationFault::Unreadable);
  }
  return bytes;
}

std::vector<std::uint8_t> PackageOf(std::span<const std::vector<std::uint8_t>> _chunks) noexcept
{
  std::vector<std::uint8_t> bytes(PACKAGE_HEADER_BYTES);
  CoreLibrary::StoreLe32(bytes.data(), PACKAGE_MARK);
  CoreLibrary::StoreLe32(bytes.data() + 4, _chunks.empty() ? 0 : static_cast<std::uint32_t>(_chunks.front().size()));
  for (const std::vector<std::uint8_t>& chunk : _chunks)
  {
    bytes.insert(bytes.end(), chunk.begin(), chunk.end());
  }
  return bytes;
}

std::vector<std::span<const std::uint8_t>> ChunksOf(const Package& _package) noexcept
{
  std::vector<std::span<const std::uint8_t>> chunks{_package.publication};
  for (const std::span<const std::uint8_t> build : _package.builds)
  {
    std::ranges::copy(PiecesOf(build), std::back_inserter(chunks));
  }
  return chunks;
}

DoorWord WordOf(PublicationFault _fault) noexcept
{
  switch (_fault)
  {
  case PublicationFault::Unreadable:
    break;
  case PublicationFault::UnsupportedVersion:
    return DoorWord::ForLaterVersion;
  case PublicationFault::PublisherUnsigned:
    return DoorWord::WrongSignature;
  case PublicationFault::BuildDiffers:
    return DoorWord::WrongComponent;
  }
  return DoorWord::NotAPackage;
}

} // namespace Neuron::AppPackage
