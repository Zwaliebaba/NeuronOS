// Tests/AppPackageTests/PackageFileTests.cpp
//
// An app as one file (ADR-142).
#include "pch.h"

#include "AppPackage/IntakeReport.h"
#include "AppPackage/PackageFile.h"
#include "Tests/AppPackageTests/Packages.h"
#include "Tests/AppPackageTests/Publisher.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::AppPackageTests
{

namespace
{

using AppPackage::PublicationFault;

void ExpectFault(PublicationFault _expected, std::span<const std::uint8_t> _bytes, const wchar_t* _message)
{
  const auto read = AppPackage::ReadPackage(_bytes);
  Assert::IsFalse(read.has_value(), _message);
  Assert::AreEqual(static_cast<int>(_expected), static_cast<int>(read.error()), _message);
}

} // namespace

TEST_CLASS(PackageFileTests)
{
public:
  TEST_METHOD(WhatWentInComesOut)
  {
    const MadeApp app = MakeApp();
    const std::vector<std::uint8_t> bytes = MakePackage(app);
    const auto package = AppPackage::ReadPackage(bytes);
    Assert::IsTrue(package.has_value());
    Assert::IsTrue(package->checked.manifest == app.manifest);
    Assert::AreEqual(app.files.size(), package->builds.size());
    for (std::size_t index = 0; index < app.files.size(); ++index)
    {
      Assert::IsTrue(std::ranges::equal(app.files[index], package->builds[index]));
    }
    const auto manifest = Encoding::WriteAppManifest(app.manifest);
    Assert::IsTrue(manifest.has_value() && package->number == Crypto::HashOf(Crypto::HashKind::AppManifest, *manifest));
    // What is published of it is what whoever makes a publication from the parts gets.
    const auto chunks = AppPackage::ComposePublication(app.manifest, std::nullopt, app.Builds());
    Assert::IsTrue(chunks.has_value() &&
                   std::ranges::equal(*chunks, AppPackage::ChunksOf(*package),
                                      [](const auto& _one, const auto& _other) { return std::ranges::equal(_one, _other); }));
  }

  TEST_METHOD(ASignedOneIsReadOnlyWithItsMakersSignature)
  {
    const Publisher publisher(0x21);
    const Publisher other(0x22);
    MadeApp app = MakeApp();
    app.manifest.publisher = Encoding::AppPublisher{.keys = publisher.Name(), .name = "Somebody"};
    const auto bytes = MakePackage(app, publisher.Sign(app.manifest));
    Assert::IsTrue(AppPackage::ReadPackage(bytes).has_value());
    for (const auto& signature : {std::optional(other.Sign(app.manifest)), std::optional<Encoding::PublisherSignature>()})
    {
      const auto refused = AppPackage::WritePackage(app.manifest, signature, app.Builds());
      Assert::IsTrue(!refused && refused.error() == PublicationFault::PublisherUnsigned);
    }
  }

  TEST_METHOD(ABitThatIsNotAsItWasIsNoticedWhereverItIs)
  {
    const Publisher publisher(0x21);
    MadeApp app = MakeApp();
    app.manifest.publisher = Encoding::AppPublisher{.keys = publisher.Name(), .name = "Somebody"};
    std::vector<std::uint8_t> bytes = MakePackage(app, publisher.Sign(app.manifest));
    // Every byte of what is read, and some of the large component.
    for (std::size_t place = 0; place < bytes.size(); place += place < 1024 ? 1 : 131'071)
    {
      bytes[place] ^= 0x10u;
      Assert::IsFalse(AppPackage::ReadPackage(bytes).has_value(), std::to_wstring(place).c_str());
      bytes[place] ^= 0x10u;
    }
    bytes.back() ^= 1u;
    ExpectFault(PublicationFault::BuildDiffers, bytes, L"the last byte of a build");
  }

  TEST_METHOD(APackageIsExactlyAsLongAsItSays)
  {
    std::vector<std::uint8_t> bytes = MakePackage(MakeApp());
    for (const std::size_t length : {std::size_t{0}, std::size_t{3}, std::size_t{7}, std::size_t{8}, bytes.size() / 2, bytes.size() - 1})
    {
      ExpectFault(PublicationFault::Unreadable, std::span(bytes).first(length), L"cut off");
    }
    bytes.push_back(0);
    ExpectFault(PublicationFault::Unreadable, bytes, L"something after it");
    ExpectFault(PublicationFault::Unreadable, std::vector<std::uint8_t>(AppPackage::PACKAGE_BYTES_MAX + 1), L"too large");
  }

  TEST_METHOD(AReportOfIntakesHasNoSecondForm)
  {
    using AppPackage::DoorOutcome;
    using AppPackage::DoorWord;
    std::size_t readable = 0;
    for (std::uint32_t outcome = 0; outcome < 256; ++outcome)
    {
      for (std::uint32_t word = 0; word < 256; ++word)
      {
        const std::array message{static_cast<std::uint8_t>(outcome), static_cast<std::uint8_t>(word)};
        if (const auto report = AppPackage::ReadIntakeReport(message))
        {
          ++readable;
          Assert::IsTrue(AppPackage::WriteIntakeReport(*report) == message);
          Assert::AreEqual(report->outcome == DoorOutcome::Refused, report->word != DoorWord::Whole);
        }
      }
    }
    Assert::AreEqual<std::size_t>(3 + 6, readable); // three outcomes without a reason, and one with each of six
    Assert::IsFalse(AppPackage::ReadIntakeReport({}).has_value());
  }
};

} // namespace Neuron::AppPackageTests
