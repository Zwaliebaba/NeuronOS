// Tests/EncodingTests/DeviceScreenTests.cpp: what is open on one device's screens.
#include "pch.h"
#include "Encoding/DeviceScreen.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::DeviceScreen;
using Encoding::EncodingFault;

[[nodiscard]] DeviceScreen TwoViews()
{
  return {.views = {{.task = Name(0x73), .app = Name(0x68), .place = {.left = -1920, .top = 40, .width = 1280, .height = 720}},
                    {.task = Name(0x73), .app = Name(0x69), .place = {.left = 0, .top = -1, .width = 1, .height = 65536}}}};
}

} // namespace

TEST_CLASS(DeviceScreenTests)
{
public:
  TEST_METHOD(TheScreen)
  {
    RequireSample(SAMPLE_SCREEN, TwoViews(), Encoding::WriteDeviceScreen, Encoding::ReadDeviceScreen);
    RequireSample(SAMPLE_EMPTY_SCREEN, DeviceScreen{}, Encoding::WriteDeviceScreen, Encoding::ReadDeviceScreen);
  }

  TEST_METHOD(AViewWithoutATaskAnAppOrASizeIsRefused)
  {
    DeviceScreen screen = TwoViews();
    screen.views[0].task = {};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteDeviceScreen(screen));
    screen = TwoViews();
    screen.views[0].app = {};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteDeviceScreen(screen));
    screen = TwoViews();
    screen.views[1].place.width = 0;
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteDeviceScreen(screen));
    screen.views[1].place.width = Encoding::VIEW_SIZE_MAX + 1;
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteDeviceScreen(screen));
  }

  TEST_METHOD(APlaceFarOutsideAnyDisplayIsRefused)
  {
    DeviceScreen screen = TwoViews();
    screen.views[0].place.left = -Encoding::VIEW_POSITION_MAX;
    Assert::IsTrue(Encoding::WriteDeviceScreen(screen).has_value());
    screen.views[0].place.left = -Encoding::VIEW_POSITION_MAX - 1;
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteDeviceScreen(screen));
    screen.views[0].place.left = 0;
    screen.views[0].place.top = Encoding::VIEW_POSITION_MAX + 1;
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteDeviceScreen(screen));
  }

  TEST_METHOD(MoreViewsThanTheCeilingAreRefused)
  {
    DeviceScreen screen = TwoViews();
    screen.views.resize(Encoding::OPEN_VIEWS_MAX, screen.views.front());
    Assert::IsTrue(Encoding::WriteDeviceScreen(screen).has_value());
    screen.views.push_back(screen.views.front());
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteDeviceScreen(screen));
  }
};

} // namespace Neuron::EncodingTests
