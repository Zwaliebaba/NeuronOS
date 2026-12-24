// Tests/EncodingTests/RuntimeScreenCallsTests.cpp: the calls between the runtime and the screen.
#include "pch.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Tests/EncodingTests/ServiceSamples.h"
#include "Tests/EncodingTests/ServiceSampleValues.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Encoding::ScreenLayer;
using Encoding::ScreenPlace;

void RequirePicture(std::string_view _sample, const Encoding::ShowPicture& _picture)
{
  RequireSample(_sample, Encoding::RuntimeToScreen{_picture}, Encoding::WriteRuntimeToScreen, Encoding::ReadRuntimeToScreen);
}

void RequireInput(std::string_view _sample, std::uint64_t _picture, bool _isReadable, const Encoding::ScreenInput& _input)
{
  const Encoding::TakeInput taken{.picture = _picture, .isQuestionReadable = _isReadable, .input = _input};
  RequireSample(_sample, Encoding::ScreenToRuntime{taken}, Encoding::WriteScreenToRuntime, Encoding::ReadScreenToRuntime);
}

[[nodiscard]] Encoding::ShowPicture Everything()
{
  return {.number = 2,
          .workspace = {0x51},
          .app = Encoding::AppPicture{.list = {0x52}, .frameItem = 6, .name = {'N', 'o', 't', 'e', 's'}},
          .request = Encoding::RequestPicture{.list = {0x53, 0x54}, .question = 4}};
}

const ScreenPlace BUTTON{.layer = ScreenLayer::Request, .item = 7, .textOffset = {}};
const ScreenPlace FIELD{.layer = ScreenLayer::Workspace, .item = 9, .textOffset = 3};

/// What an optional holds. A test that finds nothing there fails.
template <class Optional> [[nodiscard]] auto& Held(Optional&& _optional)
{
  if (!_optional.has_value())
  {
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::Fail(L"there is nothing here");
  }
  return *_optional;
}

} // namespace

TEST_CLASS(RuntimeScreenCallsTests)
{
public:
  TEST_METHOD(APictureIsTheKnownBytes)
  {
    RequirePicture(SAMPLE_SHOW_WORKSPACE, {.number = 1, .workspace = {0x51}, .app = {}, .request = {}});
    RequirePicture(SAMPLE_SHOW_EVERYTHING, Everything());
    const auto answer = [](std::string_view _sample, const Encoding::RuntimeToScreenAnswer& _answer)
    { RequireSample(_sample, _answer, Encoding::WriteRuntimeToScreenAnswer, Encoding::ReadRuntimeToScreenAnswer); };
    answer(SAMPLE_PICTURE_SHOWN, Done<Encoding::RuntimeToScreenAnswer>(Encoding::PictureShown{}));
    answer(SAMPLE_PICTURE_SHOWN_WITHOUT_APP, Done<Encoding::RuntimeToScreenAnswer>(Encoding::PictureShown{.isAppLeftOut = true}));
    answer(
      SAMPLE_PICTURE_REFUSED,
      {.outcome = PCode::Outcome::Rejected, .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::PictureRefused), .results = {}});
  }

  TEST_METHOD(WhatThePersonDoesIsTheKnownBytes)
  {
    RequireInput(SAMPLE_SURFACE_CHANGED, 0, false,
                 Encoding::SurfaceChanged{.widthSteps = 81920, .heightSteps = 43520, .isVisible = true, .isFocused = false});
    RequireInput(SAMPLE_KEY_PRESSED, 2, true,
                 Encoding::KeyPressed{.key = 52, .hasShift = true, .hasControl = false, .hasAlternate = false, .isRepeated = true});
    RequireInput(SAMPLE_TEXT_TYPED, 1, false, Encoding::TextTyped{.text = {0xC3, 0xA9}});
    RequireInput(SAMPLE_POINTER_PRESSED, 2, true, Encoding::PointerPressed{.place = BUTTON, .button = Encoding::ScreenButton::Primary});
    RequireInput(SAMPLE_POINTER_RELEASED, 2, false, Encoding::PointerReleased{.place = {}, .button = Encoding::ScreenButton::Secondary});
    RequireInput(SAMPLE_POINTER_MOVED, 1, false, Encoding::PointerMoved{.place = FIELD});
    RequireInput(SAMPLE_SCROLLED, 1, false, Encoding::Scrolled{.place = FIELD, .rightSteps = 64, .downSteps = -64});
    RequireInput(SAMPLE_PRESSES_LOST, 1, false, Encoding::PressesLost{});
    RequireSample(SAMPLE_INPUT_TAKEN, Done<Encoding::ScreenToRuntimeAnswer>(Encoding::InputTaken{}), Encoding::WriteScreenToRuntimeAnswer,
                  Encoding::ReadScreenToRuntimeAnswer);
  }

  TEST_METHOD(WhatContradictsItselfIsRefused)
  {
    Encoding::ShowPicture picture = Everything();
    picture.number = 0;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteRuntimeToScreen(picture));
    picture = Everything();
    Held(picture.app).frameItem = 0;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteRuntimeToScreen(picture));
    picture = Everything();
    Held(picture.app).name.clear(); // an app that is not named can't be told apart
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteRuntimeToScreen(picture));

    const auto moved = [](const ScreenPlace& _place)
    {
      return Encoding::WriteScreenToRuntime(
        Encoding::TakeInput{.picture = 1, .isQuestionReadable = false, .input = Encoding::PointerMoved{.place = _place}});
    };
    RequireFault(EncodingFault::Contradiction, moved({.layer = ScreenLayer::App, .item = 0, .textOffset = {}}));
    RequireFault(EncodingFault::Contradiction, moved({.layer = ScreenLayer::None, .item = 1, .textOffset = {}}));
    RequireFault(EncodingFault::Contradiction, moved({.layer = ScreenLayer::None, .item = 0, .textOffset = 1}));
    RequireFault(EncodingFault::Contradiction, Encoding::WriteScreenToRuntime(Encoding::TakeInput{
                                                 .picture = 0, .isQuestionReadable = true, .input = Encoding::PressesLost{}}));
  }
};

} // namespace Neuron::EncodingTests
