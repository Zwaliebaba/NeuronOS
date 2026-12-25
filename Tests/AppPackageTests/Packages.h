// Tests/AppPackageTests/Packages.h
//
// An app whose components are a few bytes that no component file is: what this library does never looks inside one.
#pragma once

#include "CppUnitTest.h"

#include "AppPackage/PackageFile.h"
#include "Crypto/HashKind.h"
#include "Encoding/AppManifest.h"
#include "Tests/AppPackageTests/Publisher.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::AppPackageTests
{

struct MadeApp
{
  Encoding::AppManifest manifest;
  std::vector<std::vector<std::uint8_t>> files; // in the manifest's order

  [[nodiscard]] std::vector<std::span<const std::uint8_t>> Builds() const
  {
    return {files.begin(), files.end()};
  }
};

/// An app of two components, the second larger than one piece.
inline MadeApp MakeApp()
{
  MadeApp app;
  app.files = {{1, 2, 3}, std::vector<std::uint8_t>(Encoding::APP_PIECE_BYTES + 5, 7)};
  std::ranges::sort(app.files, {},
                    [](const std::vector<std::uint8_t>& _file) { return Crypto::HashOf(Crypto::HashKind::Component, _file); });
  app.manifest.name = "Board";
  app.manifest.mark.fill(9);
  app.manifest.version = 1;
  for (const std::vector<std::uint8_t>& file : app.files)
  {
    app.manifest.components.push_back(
      {.builds = {{.pcodeVersion = 1, .component = Crypto::HashOf(Crypto::HashKind::Component, file), .memoryBytes = 64}}});
  }
  return app;
}

inline std::vector<std::uint8_t> MakePackage(const MadeApp& _app, const std::optional<Encoding::PublisherSignature>& _publisher = {})
{
  auto package = AppPackage::WritePackage(_app.manifest, _publisher, _app.Builds());
  Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(package.has_value(), L"the package can be written");
  return std::move(*package);
}

} // namespace Neuron::AppPackageTests
