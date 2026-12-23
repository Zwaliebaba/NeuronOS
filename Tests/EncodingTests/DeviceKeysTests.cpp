// Tests/EncodingTests/DeviceKeysTests.cpp
#include "pch.h"
#include "Encoding/DeviceKeys.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <cstddef>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Bytes = std::vector<std::uint8_t>;

[[nodiscard]] Encoding::DeviceKeys KeysOfDevice()
{
  return {.sealing = Encoding::KeySealing::Open,
          .identity = Name(0xC1),
          .device = Name(0x11),
          .certificate = Name(0x12),
          .deviceKeys = {{1, Bytes(32, 0xC2)}},
          .workingKeys = {{1, Bytes(32, 0xC3)}, {2, Bytes(128, 0xC4)}},
          .unwrappingKeys = {{257, Bytes(32, 0xC5)}}};
}

} // namespace

TEST_CLASS(DeviceKeysTests)
{
public:
  TEST_METHOD(TheRecordTheFixtureToolWrites)
  {
    RequireSample(SAMPLE_KEYS_OF_DEVICE, KeysOfDevice(), Encoding::WriteDeviceKeys, Encoding::ReadDeviceKeys);
    const Encoding::TimeFloor floor{.timeNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS, .loweredToNanoseconds = START_NANOSECONDS};
    RequireSample(SAMPLE_FLOOR, floor, Encoding::WriteTimeFloor, Encoding::ReadTimeFloor);
  }

  TEST_METHOD(TheKeysOfAMachineThatIsNoDeviceYet)
  {
    Encoding::MachineKeys keys{
      .sealing = Encoding::KeySealing::Open, .signingKeys = {{1, Bytes(32, 0xC6)}}, .unwrappingKeys = {{257, Bytes(32, 0xC7)}}};
    RequireSample(SAMPLE_KEYS_OF_MACHINE, keys, Encoding::WriteMachineKeys, Encoding::ReadMachineKeys);
    // Neither record reads as the other: a machine is a device, or it is none.
    Assert::IsFalse(Encoding::ReadDeviceKeys(BytesOf(SAMPLE_KEYS_OF_MACHINE)).has_value());
    Assert::IsFalse(Encoding::ReadMachineKeys(BytesOf(SAMPLE_KEYS_OF_DEVICE)).has_value());
    keys.unwrappingKeys.clear();
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteMachineKeys(keys));
  }

  TEST_METHOD(EverySealingButTheOpenOneIsRefused)
  {
    Bytes bytes = BytesOf(SAMPLE_KEYS_OF_DEVICE);
    bytes[2] = 0;
    RequireFault(EncodingFault::UnknownNumber, Encoding::ReadDeviceKeys(bytes));
    bytes[2] = 2;
    RequireFault(EncodingFault::UnknownNumber, Encoding::ReadDeviceKeys(bytes));
  }

  TEST_METHOD(SecretsStandInOrderAndHaveASize)
  {
    Encoding::DeviceKeys keys = KeysOfDevice();
    keys.deviceKeys.clear();
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteDeviceKeys(keys));
    keys = KeysOfDevice();
    keys.workingKeys = {{2, Bytes(128, 1)}, {1, Bytes(32, 1)}};
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteDeviceKeys(keys));
    keys = KeysOfDevice();
    keys.workingKeys = {{1, Bytes{}}};
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteDeviceKeys(keys));
    keys.workingKeys = {{1, Bytes(Encoding::SIGNING_SECRET_BYTES_MAX + 1, 1)}};
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteDeviceKeys(keys));
  }

  TEST_METHOD(AFloorOfZeroIsNoTime)
  {
    RequireFault(EncodingFault::TimeOutOfRange, Encoding::WriteTimeFloor({}));
  }
};

} // namespace Neuron::EncodingTests
