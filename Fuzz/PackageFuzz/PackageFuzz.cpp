// Fuzz/PackageFuzz/PackageFuzz.cpp
//
// The fuzz target of what reads a stranger's package (AGENTS.md §3; ADR-142). The first byte of an input says what the
// rest is, as Build/RunFuzz.py writes the seeds: 0 for a package as it comes through the door, and 1 for a component,
// which is put into a package that says of it what its reader says.
//
// `Intake` and the runtime both read a package, and here both are held to the same: what one of them passes, the other
// can read, with the same number. What was read can be taken apart into the chunks of a version and put together again.
// And the runtime can say what it is without an app to hold it against. Anything else stops the process, and libFuzzer
// keeps the input that did it.
#include "pch.h"
#include "AppPackage/PackageFile.h"
#include "Crypto/HashKind.h"
#include "IntakeCore/PackageCheck.h"
#include "Runtime/ComponentShape.h"
#include "RuntimeServiceCore/PackageFacts.h"
#include "RuntimeServiceCore/RuntimeCore.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::PackageFuzz
{
namespace
{

/// Stops the process when a promise does not hold: libFuzzer reports it and keeps the input.
void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

void CheckBytes(std::span<const std::uint8_t> _bytes) noexcept
{
  static const std::vector<PCode::InterfaceShape> KNOWN = RuntimeServiceCore::KnownInterfaces(RuntimeServiceCore::StandardInterfaces());
  const AppPackage::DoorWord word = IntakeCore::CheckPackage(_bytes);
  const auto package = AppPackage::ReadPackage(_bytes);
  if (!package)
  {
    Require(word != AppPackage::DoorWord::Whole && word == AppPackage::WordOf(package.error()));
    return;
  }
  std::vector<std::vector<std::uint8_t>> chunks;
  for (const std::span<const std::uint8_t> chunk : AppPackage::ChunksOf(*package))
  {
    chunks.emplace_back(chunk.begin(), chunk.end());
  }
  Require(std::ranges::equal(AppPackage::PackageOf(chunks), _bytes));

  // Also of one that Intake refuses, because an Intake that was taken over passes it on.
  if (RuntimeServiceCore::FaultOf(*package, KNOWN) != Views::PackageEnd::None)
  {
    return;
  }
  const auto facts = RuntimeServiceCore::FactsOf(*package, {}, {}, KNOWN,
                                                 [](const Crypto::Hash256& /*app*/) { return std::vector<Views::PackageObject>{}; });
  Require(facts.has_value() && !facts->app && facts->number == package->number);
  Require(facts->imports.size() <= RuntimeServiceCore::APP_IMPORTS_MAX);
}

void CheckComponent(std::span<const std::uint8_t> _file) noexcept
{
  const auto shape = Runtime::ReadComponentShape(_file);
  Encoding::AppManifest manifest;
  manifest.name = "A";
  manifest.version = 1;
  Encoding::ComponentBuild build;
  build.pcodeVersion = PCode::PCODE_VERSION;
  build.component = Crypto::HashOf(Crypto::HashKind::Component, _file);
  build.memoryBytes = shape ? shape->memoryBytes : 0;
  build.frameSlotCount = shape ? shape->frameSlotCount : 0;
  Encoding::AppComponent component;
  component.interfaces = shape ? shape->interfaces : std::vector<PCode::InterfaceShape>{};
  component.builds.push_back(build);
  manifest.components.push_back(component);
  const auto package = AppPackage::WritePackage(manifest, std::nullopt, std::array{_file});
  if (!package)
  {
    return; // more than a manifest holds
  }
  Require(IntakeCore::CheckPackage(*package) == (shape ? AppPackage::DoorWord::Whole : AppPackage::DoorWord::WrongComponent));
  CheckBytes(*package);
}

} // namespace
} // namespace Neuron::PackageFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  const std::span<const std::uint8_t> bytes(_data, _size);
  if (bytes.empty())
  {
    return 0;
  }
  if (bytes[0] == 0)
  {
    Neuron::PackageFuzz::CheckBytes(bytes.subspan(1));
  }
  else if (bytes[0] == 1)
  {
    Neuron::PackageFuzz::CheckComponent(bytes.subspan(1));
  }
  return 0;
}
