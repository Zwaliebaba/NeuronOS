// Tests/IntakeCoreTests/RealApp.h
//
// An app of one component that the reader takes, assembled in the test's own process.
#pragma once

#include "CppUnitTest.h"

#include "AppPackage/PackageFile.h"
#include "Crypto/HashKind.h"
#include "Encoding/AppManifest.h"
#include "Runtime/ComponentShape.h"
#include "Tools/Assembler/Assembler.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::IntakeCoreTests
{

inline constexpr std::string_view APP_TEXT = R"pasm(
.version 1
.memory 1024
.frames 32
.interface Console fused import
  .operation Write write
    .param array 1 { u8*1 @0 }
.end
.interface Program fused export
  .operation Run write
    .export Run
.end
.rodata
hello: .bytes "hello"
.function Run returns params 1 slots 5
    const32 s2, 1
    const32 s3, hello
    const32 s4, 5
    calli   s1, Console.Write
    ret     s1
.end
)pasm";

inline std::vector<std::uint8_t> Component()
{
  auto file = Assembler::Assemble(APP_TEXT);
  Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(file.has_value(), L"the test component must assemble");
  return std::move(*file);
}

/// The app, with a manifest that says of these bytes what is true of the component above.
inline Encoding::AppManifest ManifestOf(std::span<const std::uint8_t> _file)
{
  const auto shape = Runtime::ReadComponentShape(Component());
  if (!shape)
  {
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::Fail(L"the test component must verify");
  }
  Encoding::AppManifest manifest;
  manifest.name = "Hello";
  manifest.version = 1;
  manifest.mark.fill(3);
  manifest.components.push_back({.interfaces = shape->interfaces,
                                 .builds = {{.pcodeVersion = 1,
                                             .component = Crypto::HashOf(Crypto::HashKind::Component, _file),
                                             .memoryBytes = shape->memoryBytes,
                                             .frameSlotCount = shape->frameSlotCount}}});
  return manifest;
}

inline std::vector<std::uint8_t> PackageOf(const Encoding::AppManifest& _manifest, std::span<const std::uint8_t> _file)
{
  const std::array builds{_file};
  auto package = AppPackage::WritePackage(_manifest, std::nullopt, builds);
  Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(package.has_value(), L"the package can be written");
  return std::move(*package);
}

inline std::vector<std::uint8_t> GoodPackage()
{
  const std::vector<std::uint8_t> file = Component();
  return PackageOf(ManifestOf(file), file);
}

} // namespace Neuron::IntakeCoreTests
