// Tests/EncodingTests/AppManifestTests.cpp: an app's manifest, and what is stored when it is published.
#include "pch.h"
#include "Encoding/AppManifest.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <algorithm>
#include <utility>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::AppManifest;
using Encoding::AppPublication;
using Encoding::EncodingFault;
using PCode::LinkKind;

[[nodiscard]] AppManifest OwnApp()
{
  return {.publisher = std::nullopt,
          .version = 3,
          .components = {{.builds = {{.pcodeVersion = 1, .component = Name(0x81), .hardware = {}, .memoryBytes = 4096},
                                     {.pcodeVersion = 2,
                                      .component = Name(0x80),
                                      .hardware = {Encoding::HardwareKind::Gpu},
                                      .memoryBytes = std::uint64_t{1} << 30U}}},
                         {.builds = {{.pcodeVersion = 1, .component = Name(0x82), .hardware = {}, .memoryBytes = 0}}}},
          .links = {{.importer = 0, .interfaceHash = Name(0x83), .exporter = 1, .kind = LinkKind::Fused},
                    {.importer = 0, .interfaceHash = Name(0x84), .exporter = 0, .kind = LinkKind::Splittable},
                    {.importer = 1, .interfaceHash = Name(0x83), .exporter = 0, .kind = LinkKind::Splittable}}};
}

[[nodiscard]] AppManifest ForeignApp()
{
  return {.publisher = *Encoding::NameOf(Pair()),
          .version = 1,
          .components = {{.builds = {{.pcodeVersion = 1, .component = Name(0x85), .hardware = {}, .memoryBytes = 0}}}},
          .links = {}};
}

[[nodiscard]] AppPublication ForeignPublication()
{
  const std::vector<std::uint8_t> manifest = BytesOf(SAMPLE_FOREIGN_APP);
  Encoding::SignatureRecord record{.subject = Crypto::HashOf(Crypto::HashKind::AppManifest, manifest), .groups = {}};
  record.groups.push_back({.keyGroup = *Encoding::NameOf(RootOne()),
                           .signatures = {{.algorithm = 1, .bytes = std::vector<std::uint8_t>(64, std::uint8_t{0x81})}}});
  record.groups.push_back({.keyGroup = *Encoding::NameOf(Pair()),
                           .signatures = {{.algorithm = 1, .bytes = std::vector<std::uint8_t>(64, std::uint8_t{0x82})},
                                          {.algorithm = 7, .bytes = std::vector<std::uint8_t>(100, std::uint8_t{0x83})}}});
  std::ranges::sort(record.groups, {}, &Encoding::GroupSignature::keyGroup);
  return {.manifest = manifest,
          .publisher = Encoding::PublisherSignature{.keys = Pair(), .signatures = *Encoding::WriteSignatureRecord(record)},
          .buildSizes = {9}};
}

void RequireRefused(EncodingFault _fault, const AppManifest& _manifest)
{
  RequireFault(_fault, Encoding::WriteAppManifest(_manifest));
}

} // namespace

TEST_CLASS(AppManifestTests)
{
public:
  TEST_METHOD(TheManifests)
  {
    RequireSample(SAMPLE_OWN_APP, SAMPLE_OWN_APP_HASH, Crypto::HashKind::AppManifest, OwnApp(), Encoding::WriteAppManifest,
                  Encoding::ReadAppManifest);
    RequireSample(SAMPLE_FOREIGN_APP, SAMPLE_FOREIGN_APP_HASH, Crypto::HashKind::AppManifest, ForeignApp(), Encoding::WriteAppManifest,
                  Encoding::ReadAppManifest);
  }

  TEST_METHOD(ThePublications)
  {
    const AppPublication own{
      .manifest = BytesOf(SAMPLE_OWN_APP), .publisher = std::nullopt, .buildSizes = {1, 0x100001, Encoding::COMPONENT_BUILD_BYTES_MAX}};
    RequireSample(SAMPLE_OWN_PUBLICATION, own, Encoding::WriteAppPublication, Encoding::ReadAppPublication);
    RequireSample(SAMPLE_FOREIGN_PUBLICATION, ForeignPublication(), Encoding::WriteAppPublication, Encoding::ReadAppPublication);
  }

  TEST_METHOD(AnAppHasAComponentAndEachOnce)
  {
    AppManifest app = OwnApp();
    app.version = 0;
    RequireRefused(EncodingFault::UnknownNumber, app);
    app = OwnApp();
    app.publisher = Crypto::Hash256{};
    RequireRefused(EncodingFault::NameMissing, app);
    app = ForeignApp();
    app.components.clear();
    RequireRefused(EncodingFault::CountOutOfRange, app);
    app = OwnApp();
    std::ranges::reverse(app.components);
    RequireRefused(EncodingFault::NotInOrder, app);
    app = ForeignApp();
    app.components.push_back(app.components[0]);
    RequireRefused(EncodingFault::NotInOrder, app);
    app = ForeignApp();
    app.components[0].builds.clear();
    RequireRefused(EncodingFault::CountOutOfRange, app);
    app = OwnApp();
    std::ranges::reverse(app.components[0].builds);
    RequireRefused(EncodingFault::NotInOrder, app);
    app = ForeignApp();
    app.components[0].builds[0].pcodeVersion = 0;
    RequireRefused(EncodingFault::UnknownNumber, app);
    app = ForeignApp();
    app.components[0].builds[0].component = {};
    RequireRefused(EncodingFault::NameMissing, app);
    app = ForeignApp();
    app.components[0].builds[0].hardware = {Encoding::HardwareKind::Gpu, Encoding::HardwareKind::Gpu};
    RequireRefused(EncodingFault::NotInOrder, app);
    app.components[0].builds[0].hardware = {static_cast<Encoding::HardwareKind>(2)};
    RequireRefused(EncodingFault::UnknownNumber, app);
  }

  TEST_METHOD(ALinkJoinsTwoComponentsOfTheApp)
  {
    AppManifest app = OwnApp();
    app.links[0].exporter = 2;
    RequireRefused(EncodingFault::Contradiction, app);
    app = OwnApp();
    app.links[2].importer = 2;
    RequireRefused(EncodingFault::Contradiction, app);
    app = OwnApp();
    app.links[1].kind = LinkKind::Fused; // within one instance there is one of each component
    RequireRefused(EncodingFault::Contradiction, app);
    app = OwnApp();
    app.links[0].interfaceHash = {};
    RequireRefused(EncodingFault::NameMissing, app);
    app = OwnApp();
    app.links[1].interfaceHash = app.links[0].interfaceHash; // one import with two ends
    RequireRefused(EncodingFault::NotInOrder, app);
    app = OwnApp();
    std::swap(app.links[0], app.links[2]);
    RequireRefused(EncodingFault::NotInOrder, app);
  }

  TEST_METHOD(ALinkKindIsOneOfTheTwo)
  {
    std::vector<std::uint8_t> bytes = BytesOf(SAMPLE_OWN_APP);
    bytes.back() = 3;
    RequireFault(EncodingFault::UnknownNumber, Encoding::ReadAppManifest(bytes));
    bytes.back() = 0;
    RequireFault(EncodingFault::UnknownNumber, Encoding::ReadAppManifest(bytes));
  }

  TEST_METHOD(ThereAreCeilings)
  {
    AppManifest app = OwnApp();
    app.components[1].builds.clear();
    for (std::uint32_t version = 1; version <= Encoding::COMPONENT_BUILDS_MAX + 1; ++version)
    {
      app.components[1].builds.push_back({.pcodeVersion = version, .component = Name(0x90), .hardware = {}, .memoryBytes = 0});
    }
    RequireRefused(EncodingFault::CountOutOfRange, app);
    app = OwnApp();
    const auto link = app.links[0];
    app.links.assign(Encoding::APP_LINKS_MAX + 1, link);
    RequireRefused(EncodingFault::CountOutOfRange, app);
    app = ForeignApp();
    const auto component = app.components[0];
    app.components.assign(Encoding::APP_COMPONENTS_MAX + 1, component);
    RequireRefused(EncodingFault::CountOutOfRange, app);

    AppPublication publication = ForeignPublication();
    publication.buildSizes = {Encoding::COMPONENT_BUILD_BYTES_MAX + 1};
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteAppPublication(publication));
    publication.buildSizes = {0};
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteAppPublication(publication));
    publication = ForeignPublication();
    publication.manifest.clear();
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteAppPublication(publication));
  }
};

} // namespace Neuron::EncodingTests
