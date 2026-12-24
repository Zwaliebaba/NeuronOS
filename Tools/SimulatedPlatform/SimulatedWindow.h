// Tools/SimulatedPlatform/SimulatedWindow.h
//
// The window of one simulated process (ADR-122): what a person did there and what is shown. It says things through the
// same InputQueue as the port for a platform, so what is held, what is lost and in what order are one piece of code. What
// is simulated is when each arrives.
#pragma once

#include "Platform/FrameCopy.h"
#include "Platform/Identifiers.h"
#include "Platform/InputQueue.h"
#include "Platform/Port.h"
#include "Platform/PortFault.h"
#include "Tools/SimulatedPlatform/Schedule.h"

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>

namespace Neuron::SimulatedPlatform
{

class SimulatedPort;

/// How a window opens, and how long it takes over things.
/// R8: a public aggregate, so plain fields.
struct WindowSettings
{
  DelayRange input{1'000, 10'000'000};  // from what the person did to the process's event
  DelayRange frame{50'000, 20'000'000}; // from ShowFrame to the window
  std::uint32_t widthPixels = 1280;
  std::uint32_t heightPixels = 720;
  std::uint32_t dotsPerInch = 96;
};

class SimulatedWindow : public std::enable_shared_from_this<SimulatedWindow>
{
public:
  SimulatedWindow(Schedule& _schedule, const WindowSettings& _settings, SimulatedPort& _holder, Platform::WindowId _id,
                  std::string_view _title) noexcept;

  /// Opens it: how it is follows.
  void Open() noexcept;

  [[nodiscard]] std::expected<void, Platform::PortFault> ShowFrame(const Platform::Frame& _frame,
                                                                   const Platform::PixelRectangle& _changed) noexcept;

  /// Ends it, by CloseWindow or with its process: nothing more is heard of it.
  void Close() noexcept;

  // ── For the person at it, who is the test ──

  /// Does something at the window, which the process hears of a little later.
  template <typename Fn> void Do(Fn _what) noexcept
  {
    _what(m_queue);
    AnnounceIfNew();
  }

  [[nodiscard]] Platform::WindowId Id() const noexcept;
  [[nodiscard]] const std::string& Title() const noexcept;
  [[nodiscard]] const Platform::KeptFrame& Shown() const noexcept;

private:
  void AnnounceIfNew() noexcept;

  Schedule& m_schedule;
  WindowSettings m_settings;
  SimulatedPort& m_holder;
  Platform::WindowId m_id;
  std::string m_title;
  Platform::InputQueue m_queue;
  Platform::KeptFrame m_shown;
  std::uint32_t m_frameWidthPixels = 0; // of the last frame given
  std::uint32_t m_frameHeightPixels = 0;
  bool m_isOpen = false; // WindowChanged has been delivered
  bool m_isFrameOut = false;
  bool m_isClosed = false;
  bool m_announced = false;
};

} // namespace Neuron::SimulatedPlatform
