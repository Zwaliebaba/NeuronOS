// Tests/ScreenCoreTests/ShownPictureTests.cpp
//
// Who can draw where (ADR-107): what tells NeuronCore's questions from an app that imitates one.
#include "pch.h"
#include "Drawing/FontSet.h"
#include "Drawing/Surface.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "ScreenCore/ShownPicture.h"
#include "ScreenCore/ShippedFonts.h"
#include "Tests/ScreenCoreTests/Pictures.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ScreenCoreTests
{

namespace
{

using Encoding::ScreenLayer;
using ScreenCore::BAND_UNITS;
using ScreenCore::EDGE_UNITS;
using ScreenCore::ShownPicture;

const Drawing::FontSet& Fonts()
{
  static const Drawing::FontSet FONTS = ScreenCore::MakeShippedFonts();
  return FONTS;
}

ShownPicture MakeShown(const Encoding::ShowPicture& _picture, const ScreenCore::WindowSize& _window = WINDOW)
{
  auto shown = ShownPicture::Make(_picture, Fonts(), _window);
  Assert::IsTrue(shown.has_value());
  return *std::move(shown);
}

Drawing::Surface Painted(const ShownPicture& _shown, const ScreenCore::WindowSize& _window = WINDOW)
{
  auto surface = Drawing::Surface::Make(_window.widthPixels, _window.heightPixels, Drawing::Color{0xFFFF00FF});
  Assert::IsTrue(surface.has_value());
  _shown.Paint(*surface);
  return *std::move(surface);
}

std::uint32_t PixelAt(const Drawing::Surface& _surface, std::int32_t _x, std::int32_t _y)
{
  return _surface.Pixels()[static_cast<std::size_t>(_y) * static_cast<std::size_t>(_surface.Bounds().right) + static_cast<std::size_t>(_x)];
}

/// The pixels no list can reach while there is a question: the band and the edge.
bool IsScreensOwn(std::int32_t _x, std::int32_t _y)
{
  return _y < BAND_UNITS || _x < EDGE_UNITS || _x >= WINDOW.widthPixels - EDGE_UNITS || _y >= WINDOW.heightPixels - EDGE_UNITS;
}

} // namespace

TEST_CLASS(ShownPictureTests)
{
public:
  TEST_METHOD(AnAppDrawsInItsFrameAndNowhereElse)
  {
    const Drawing::Surface without = Painted(MakeShown(Picture(1)));
    const ShownPicture shown = MakeShown(PictureWithApp(2, GreedyAppList()));
    const Drawing::Surface with = Painted(shown);
    Assert::IsFalse(shown.IsAppLeftOut());
    for (std::int32_t y = BAND_UNITS; y < WINDOW.heightPixels; ++y)
    {
      for (std::int32_t x = 0; x < WINDOW.widthPixels; ++x)
      {
        const bool isInFrame = x >= 100 && x < 300 && y >= BAND_UNITS + 100 && y < BAND_UNITS + 200;
        Assert::AreEqual(isInFrame ? APP_COLOR.value : PixelAt(without, x, y), PixelAt(with, x, y));
      }
    }
  }

  TEST_METHOD(WhatMarksAQuestionIsThereOnlyWithAQuestionWhateverAnAppDraws)
  {
    // The app hands over the very list of a question, and one that fills everything with the color of the mark.
    const Drawing::Surface asked = Painted(MakeShown(PictureWithQuestion(1, 1)));
    const std::uint32_t mark = PixelAt(asked, 0, WINDOW.heightPixels - 1);
    const std::vector<std::vector<std::uint8_t>> imitations{
      QuestionList(), ListWriter().Box(APP_ITEM, Units(-2000, -2000, 5000, 5000), Drawing::Color{mark}).End().Bytes()};
    std::uint64_t number = 2;
    for (const auto& imitation : imitations)
    {
      const Drawing::Surface imitated = Painted(MakeShown(PictureWithApp(number++, imitation)));
      for (std::int32_t y = 0; y < WINDOW.heightPixels; ++y)
      {
        for (std::int32_t x = 0; x < WINDOW.widthPixels; ++x)
        {
          if (IsScreensOwn(x, y))
            Assert::AreNotEqual(mark, PixelAt(imitated, x, y), L"an app reached what marks a question");
        }
      }
    }
    // The mark goes all the way around, and up to the top.
    for (std::int32_t x = 0; x < WINDOW.widthPixels; ++x)
    {
      Assert::AreEqual(mark, PixelAt(asked, x, 0));
      Assert::AreEqual(mark, PixelAt(asked, x, WINDOW.heightPixels - EDGE_UNITS));
    }
    for (std::int32_t y = 0; y < WINDOW.heightPixels; ++y)
    {
      Assert::AreEqual(mark, PixelAt(asked, EDGE_UNITS - 1, y));
      Assert::AreEqual(mark, PixelAt(asked, WINDOW.widthPixels - EDGE_UNITS, y));
    }
  }

  TEST_METHOD(AQuestionCanNotCoverItsOwnMark)
  {
    Encoding::ShowPicture picture = Picture(1);
    picture.request = Encoding::RequestPicture{.list = GreedyAppList(), .question = 1};
    const Drawing::Surface greedy = Painted(MakeShown(picture));
    for (std::int32_t x = 0; x < WINDOW.widthPixels; ++x)
      Assert::AreEqual(PixelAt(greedy, 0, 0), PixelAt(greedy, x, WINDOW.heightPixels - 1));
    Assert::AreEqual(APP_COLOR.value, PixelAt(greedy, EDGE_UNITS, BAND_UNITS));
  }

  TEST_METHOD(ThePointerIsOnTheQuestionAloneWhileThereIsOne)
  {
    const ShownPicture shown = MakeShown(PictureWithQuestion(1, 7));
    Assert::IsTrue(shown.Question() == 7);
    Assert::IsTrue(shown.PlaceAt({.x = 210, .y = BAND_UNITS + 190}) ==
                   Encoding::ScreenPlace{.layer = ScreenLayer::Request, .item = APPROVE_ITEM, .textOffset = {}});
    Assert::IsTrue(shown.PlaceAt({.x = 110, .y = BAND_UNITS + 110}) == Encoding::ScreenPlace{}, L"the app is still pressed");
    Assert::IsTrue(shown.PlaceAt({.x = 20, .y = 400}) == Encoding::ScreenPlace{}, L"the workspace is still pressed");
    Assert::IsTrue(shown.PlaceAt({.x = 300, .y = 5}) == Encoding::ScreenPlace{});
  }

  TEST_METHOD(ThePointerIsOnTheAppInItsFrameAndOnTheWorkspaceBesideIt)
  {
    const ShownPicture shown = MakeShown(PictureWithApp(1, GreedyAppList()));
    Assert::IsTrue(shown.PlaceAt({.x = 110, .y = BAND_UNITS + 110}).layer == ScreenLayer::App);
    Assert::IsTrue(shown.PlaceAt({.x = 99, .y = BAND_UNITS + 110}) ==
                   Encoding::ScreenPlace{.layer = ScreenLayer::Workspace, .item = WORKSPACE_ITEM, .textOffset = {}});
    // Where an app has nothing of its own, its frame is there.
    const ShownPicture small = MakeShown(PictureWithApp(2, ListWriter().Box(APP_ITEM, Units(0, 0, 10, 10), APP_COLOR).End().Bytes()));
    Assert::IsTrue(small.PlaceAt({.x = 150, .y = BAND_UNITS + 150}) ==
                   Encoding::ScreenPlace{.layer = ScreenLayer::Workspace, .item = FRAME_ITEM, .textOffset = {}});
  }

  TEST_METHOD(AQuestionIsWholeOnlyIfAllOfItCanBeRead)
  {
    Assert::IsTrue(MakeShown(PictureWithQuestion(1, 1)).IsQuestionWhole());
    // The window is too small for it.
    Assert::IsFalse(MakeShown(PictureWithQuestion(1, 1), {.widthPixels = 640, .heightPixels = 270, .dotsPerInch = 96}).IsQuestionWhole());
    Assert::IsFalse(MakeShown(PictureWithQuestion(1, 1), {.widthPixels = 640, .heightPixels = 480, .dotsPerInch = 192}).IsQuestionWhole());
    // Its text goes on below the window, though its box does not.
    std::string longText;
    for (int line = 0; line < 40; ++line)
      longText += "One more thing to know. ";
    Encoding::ShowPicture picture = Picture(1);
    picture.request = Encoding::RequestPicture{.list = QuestionList(longText), .question = 1};
    Assert::IsFalse(MakeShown(picture).IsQuestionWhole());
  }

  TEST_METHOD(AnAppsBrokenListIsLeftOutAndNeuronCoresOwnIsRefused)
  {
    const std::vector<std::uint8_t> broken{1, 2, 3};
    const ShownPicture shown = MakeShown(PictureWithApp(1, broken));
    Assert::IsTrue(shown.IsAppLeftOut());
    // So is one with no frame.
    Encoding::ShowPicture frameless = PictureWithApp(1, GreedyAppList());
    Assert::IsTrue(frameless.app.has_value());
    frameless.app->frameItem = 77;
    Assert::IsTrue(MakeShown(frameless).IsAppLeftOut());

    Encoding::ShowPicture noWorkspace = Picture(1);
    noWorkspace.workspace = broken;
    Assert::IsFalse(ShownPicture::Make(noWorkspace, Fonts(), WINDOW).has_value());
    Encoding::ShowPicture noQuestion = Picture(1);
    noQuestion.request = Encoding::RequestPicture{.list = broken, .question = 1};
    Assert::IsFalse(ShownPicture::Make(noQuestion, Fonts(), WINDOW).has_value());
  }

  TEST_METHOD(EveryWindowThereCanBeIsDrawn)
  {
    for (const ScreenCore::WindowSize window : {ScreenCore::WindowSize{1, 1, 96}, {20, 3, 480}, {5, 900, 48}, {1300, 40, 144}})
    {
      static_cast<void>(Painted(MakeShown(PictureWithQuestion(1, 1), window), window));
      const auto waiting = ShownPicture::MakeWaiting(Fonts(), window);
      Assert::IsTrue(waiting.has_value());
      static_cast<void>(Painted(*waiting, window));
      static_cast<void>(ScreenCore::RoomIn(window));
    }
  }
};

} // namespace Neuron::ScreenCoreTests
