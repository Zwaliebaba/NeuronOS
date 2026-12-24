// Tests/IntakeCoreTests/PackageCheckTests.cpp
//
// What is found out about a package before anybody is asked about it (ADR-142).
#include "pch.h"

#include "IntakeCore/PackageCheck.h"
#include "Tests/IntakeCoreTests/RealApp.h"

#include <cstdint>
#include <span>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::IntakeCoreTests
{

namespace
{

using AppPackage::DoorWord;

void Expect(DoorWord _expected, std::span<const std::uint8_t> _package, const wchar_t* _message)
{
  Assert::AreEqual(static_cast<int>(_expected), static_cast<int>(IntakeCore::CheckPackage(_package)), _message);
}

} // namespace

TEST_CLASS(PackageCheckTests)
{
public:
  TEST_METHOD(APackageThatSaysWhatIsTrueIsWhole)
  {
    Expect(DoorWord::Whole, GoodPackage(), L"");
  }

  TEST_METHOD(AComponentThatIsNotAsTheManifestSaysIsRefused)
  {
    const std::vector<std::uint8_t> file = Component();
    const Encoding::AppManifest good = ManifestOf(file);

    Encoding::AppManifest manifest = good;
    manifest.components[0].builds[0].memoryBytes += 8;
    Expect(DoorWord::WrongComponent, PackageOf(manifest, file), L"another size of memory");
    manifest = good;
    manifest.components[0].builds[0].frameSlotCount -= 1;
    Expect(DoorWord::WrongComponent, PackageOf(manifest, file), L"another number of slots");
    manifest = good;
    manifest.components[0].interfaces.pop_back();
    Expect(DoorWord::WrongComponent, PackageOf(manifest, file), L"an interface that is not said");
    manifest = good;
    manifest.components[0].interfaces[0].operations[0] = PCode::OperationKind::Read;
    Expect(DoorWord::WrongComponent, PackageOf(manifest, file), L"a write that is called a read");
  }

  TEST_METHOD(BytesThatAreNoComponentAreRefused)
  {
    std::vector<std::uint8_t> file = Component();
    file.pop_back();
    Expect(DoorWord::WrongComponent, PackageOf(ManifestOf(file), file), L"a component that is cut off");
    const std::vector<std::uint8_t> nothing{1, 2, 3};
    Expect(DoorWord::WrongComponent, PackageOf(ManifestOf(nothing), nothing), L"three bytes");
  }

  TEST_METHOD(AnAppForALaterKindOfCodeSaysSo)
  {
    const std::vector<std::uint8_t> file = Component();
    Encoding::AppManifest manifest = ManifestOf(file);
    manifest.components[0].builds[0].pcodeVersion = 2;
    Expect(DoorWord::ForLaterVersion, PackageOf(manifest, file), L"");
  }

  TEST_METHOD(EveryWayToBeNoPackageHasItsWord)
  {
    std::vector<std::uint8_t> bytes = GoodPackage();
    bytes.back() ^= 1u;
    Expect(DoorWord::WrongComponent, bytes, L"a build that is not the one named");
    bytes.pop_back();
    Expect(DoorWord::NotAPackage, bytes, L"cut off");
    Expect(DoorWord::NotAPackage, {}, L"nothing");
  }
};

} // namespace Neuron::IntakeCoreTests
