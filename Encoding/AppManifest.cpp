// Encoding/AppManifest.cpp
#include "pch.h"
#include "Encoding/AppManifest.h"
#include "CoreLibrary/PlainText.h"
#include "Encoding/SharedLayouts.h"

#include <utility>

namespace Neuron::Encoding
{

/// A name that a person will be shown. Its bytes are held to the rule here, so no reader of a manifest has to.
template <class Archive> void DescribeShownName(Archive& _archive, typename Archive::template Field<std::string>& _name) noexcept
{
  std::vector<std::uint8_t> bytes(_name.begin(), _name.end());
  _archive.Bytes(bytes, 1, APP_NAME_BYTES_MAX);
  const std::string name(bytes.begin(), bytes.end());
  _archive.Require(CoreLibrary::IsPlainText(name), EncodingFault::NotPlainText);
  if constexpr (Archive::IS_READER)
  {
    _name = name;
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AppComponent>& _component) noexcept
{
  DescribeInterfaces(_archive, _component.interfaces);
  std::uint32_t previous = 0;
  _archive.List(_component.builds, 1, COMPONENT_BUILDS_MAX,
                [&_archive, &previous](auto& _build)
                {
                  _archive.U32(_build.pcodeVersion);
                  _archive.Require(_build.pcodeVersion != 0, EncodingFault::UnknownNumber);
                  _archive.Require(previous < _build.pcodeVersion, EncodingFault::NotInOrder);
                  previous = _build.pcodeVersion;
                  DescribeName(_archive, _build.component);
                  DescribeNumbers(_archive, _build.hardware, 0, HARDWARE_KINDS_MAX);
                  _archive.U64(_build.memoryBytes);
                  _archive.U64(_build.frameSlotCount);
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AppManifest>& _manifest) noexcept
{
  DescribeShownName(_archive, _manifest.name);
  DescribeName(_archive, _manifest.mark);
  _archive.Optional(_manifest.publisher,
                    [&_archive](auto& _publisher)
                    {
                      DescribeName(_archive, _publisher.keys);
                      DescribeShownName(_archive, _publisher.name);
                    });
  _archive.U64(_manifest.version);
  _archive.Require(_manifest.version != 0, EncodingFault::UnknownNumber);

  Crypto::Hash256 previousComponent{};
  _archive.List(_manifest.components, 1, APP_COMPONENTS_MAX,
                [&_archive, &previousComponent](auto& _component)
                {
                  Describe(_archive, _component);
                  if (!_component.builds.empty())
                  {
                    _archive.Require(previousComponent < _component.builds.front().component, EncodingFault::NotInOrder);
                    previousComponent = _component.builds.front().component;
                  }
                });

  const std::size_t componentCount = _manifest.components.size();
  std::pair<std::uint32_t, Crypto::Hash256> previousLink{};
  _archive.List(_manifest.links, 0, APP_LINKS_MAX,
                [&_archive, &previousLink, componentCount](auto& _link)
                {
                  _archive.U32(_link.importer);
                  DescribeName(_archive, _link.interfaceHash);
                  _archive.U32(_link.exporter);
                  _archive.Enumerated(_link.kind);
                  _archive.Require(_link.importer < componentCount && _link.exporter < componentCount, EncodingFault::Contradiction);
                  // A splittable link may lead to another instance of the same component. Inside one there is one of each.
                  _archive.Require(_link.kind == PCode::LinkKind::Splittable || _link.importer != _link.exporter,
                                   EncodingFault::Contradiction);
                  const std::pair<std::uint32_t, Crypto::Hash256> link{_link.importer, _link.interfaceHash};
                  _archive.Require(previousLink < link, EncodingFault::NotInOrder);
                  previousLink = link;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PublisherSignature>& _signature) noexcept
{
  Describe(_archive, _signature.keys);
  _archive.Bytes(_signature.signatures, 1, SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AppPublication>& _publication) noexcept
{
  _archive.Bytes(_publication.manifest, 1, APP_MANIFEST_BYTES_MAX);
  _archive.Optional(_publication.publisher, [&_archive](auto& _signature) { Describe(_archive, _signature); });
  _archive.List(_publication.buildSizes, 1, APP_COMPONENTS_MAX * COMPONENT_BUILDS_MAX,
                [&_archive](auto& _bytes)
                {
                  _archive.U64(_bytes);
                  _archive.Require(_bytes >= 1 && _bytes <= COMPONENT_BUILD_BYTES_MAX, EncodingFault::SizeOutOfRange);
                });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteAppManifest(const AppManifest& _manifest) noexcept
{
  return WriteRecord(_manifest, APP_MANIFEST_VERSION, APP_MANIFEST_BYTES_MAX);
}

std::expected<AppManifest, EncodingFault> ReadAppManifest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<AppManifest>(_bytes, APP_MANIFEST_VERSION, APP_MANIFEST_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteAppPublication(const AppPublication& _publication) noexcept
{
  return WriteRecord(_publication, APP_PUBLICATION_VERSION, APP_PUBLICATION_BYTES_MAX);
}

std::expected<AppPublication, EncodingFault> ReadAppPublication(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<AppPublication>(_bytes, APP_PUBLICATION_VERSION, APP_PUBLICATION_BYTES_MAX);
}

} // namespace Neuron::Encoding
