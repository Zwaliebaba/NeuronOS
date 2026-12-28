// ScreenCore/ShownPicture.h
//
// One picture of the whole window: the lists the runtime gave, each in the place that is its own, and what the screen
// draws itself (ADR-106, ADR-107). From the bottom up:
//
//   the workspace, below the band;
//   one app, cut off at the box of the workspace's item that is its frame;
//   a shade over both, and a question of NeuronCore's, inside the edge;
//   the band along the top, and the edge around the window while there is a question.
//
// While the person sits with the fallback key (ADR-158) none of that is there: the screen draws a page of its own over
// the whole window, under the band and the edge of a question, and no list has any part in it.
//
// The last two are drawn from here and last of all, and nothing that comes in a list can be over them. That is what
// tells a question of NeuronCore's from an app that draws one: the band says it in words and in a color it has at no other
// time, and the edge closes around the window, both where no app reaches.
#pragma once

#include "Drawing/DrawList.h"
#include "Drawing/FontSet.h"
#include "Drawing/Geometry.h"
#include "Drawing/Scene.h"
#include "Drawing/Surface.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "ScreenCore/KeySitting.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Neuron::ScreenCore
{

inline constexpr std::int32_t BAND_UNITS = 34;
inline constexpr std::int32_t EDGE_UNITS = 7;

/// The window a picture is made for.
/// R8: a public aggregate, so plain fields.
struct WindowSize
{
  std::int32_t widthPixels = 0;
  std::int32_t heightPixels = 0;
  std::uint32_t dotsPerInch = 96;

  bool operator==(const WindowSize&) const = default;
};

/// A display's own number, held to what can be drawn (Drawing/Scene.h).
[[nodiscard]] std::uint32_t DrawableDotsPerInch(std::uint32_t _reported) noexcept;

/// The room the workspace has in a window: all of it but the band.
[[nodiscard]] Encoding::SurfaceChanged RoomIn(const WindowSize& _window) noexcept;

/// One item of a picture as its list describes it, and where it can be pressed.
/// R8: a public aggregate, so plain fields.
struct DescribedItem
{
  Encoding::ScreenLayer layer = Encoding::ScreenLayer::None;
  Drawing::Role role = Drawing::Role::None;
  std::uint32_t states = 0;
  std::string name;
  std::string value;
  std::string text;                // what is written right in it, a line for each text
  Drawing::PixelRectangle visible; // empty where nothing of it can be seen
};

class ShownPicture
{
public:
  /// Nothing when a list of NeuronCore's own breaks a rule. An app's that does is left out. The fonts outlive the
  /// picture, and the window has at least one pixel. With `_isAppKeptAway` the app's list is not read at all, and the
  /// picture is as if no app were open: that is for while this process holds a fallback key (ADR-158).
  [[nodiscard]] static std::optional<ShownPicture> Make(const Encoding::ShowPicture& _picture, const Drawing::FontSet& _fonts,
                                                        const WindowSize& _window, bool _isAppKeptAway = false) noexcept;
  /// What is there to see before the runtime has said anything.
  [[nodiscard]] static std::optional<ShownPicture> MakeWaiting(const Drawing::FontSet& _fonts, const WindowSize& _window) noexcept;
  /// The page of a sitting with the fallback key, and nothing of what the runtime showed. `_number` is that of the last
  /// picture the runtime asked for, which the room of the window is still said of.
  [[nodiscard]] static std::optional<ShownPicture> MakeSitting(const ShownSitting& _sitting, std::uint64_t _number,
                                                               const Drawing::FontSet& _fonts, const WindowSize& _window) noexcept;

  /// The page that stays when the runtime took a sitting away while the person typed into it (ADR-159). It is the
  /// screen's own, as the sitting's.
  [[nodiscard]] static std::optional<ShownPicture> MakeSittingClosed(std::uint64_t _number, const Drawing::FontSet& _fonts,
                                                                     const WindowSize& _window) noexcept;

  [[nodiscard]] std::uint64_t Number() const noexcept;
  [[nodiscard]] bool IsAppLeftOut() const noexcept;
  /// The question's number, if there is one, and whether every word of it is inside the window and none is cut off.
  [[nodiscard]] std::optional<std::uint64_t> Question() const noexcept;
  [[nodiscard]] bool IsQuestionWhole() const noexcept;
  /// It is the page of a sitting with the fallback key, and whether that page says that the screen is at work.
  [[nodiscard]] bool IsSitting() const noexcept;
  [[nodiscard]] bool IsSittingAtWork() const noexcept;
  /// It is the page that says a sitting was closed. IsSitting is true of it too.
  [[nodiscard]] bool IsSittingClosed() const noexcept;

  /// Draws all of it on a surface as large as the window.
  void Paint(Drawing::Surface& _surface) const noexcept;

  /// Everything in the lists, in the order it is drawn. An app describes what it likes, and its layer says that it did.
  [[nodiscard]] std::vector<DescribedItem> Describe() const noexcept;

  [[nodiscard]] Encoding::ScreenPlace PlaceAt(Drawing::PixelPoint _point) const noexcept;

private:
  ShownPicture() noexcept = default;

  WindowSize m_window;
  std::uint64_t m_number = 0;
  std::optional<Drawing::Scene> m_workspace;
  std::optional<Drawing::Scene> m_app;
  std::uint32_t m_appFrame = 0;
  Drawing::PixelRectangle m_appClip;
  std::optional<Drawing::Scene> m_request;
  std::uint64_t m_question = 0;
  std::optional<Drawing::Scene> m_own; // the band and the edge
  bool m_isAppLeftOut = false;
  bool m_isQuestionWhole = false;
  bool m_isSitting = false;
  bool m_isSittingAtWork = false;
  bool m_isSittingClosed = false;
};

} // namespace Neuron::ScreenCore
