// ScreenCore/ScreenProgram.h
//
// The screen's process (ADR-106, ADR-123): the one window of an installation, for the person who sits there. It has two
// channels, the launcher's and the runtime's. The runtime says what is to be seen, and it draws that; what the person does
// goes to the runtime with the picture that they had before them.
//
// It decides nothing and keeps nothing. It holds no key of the device, reads no object and signs nothing of its own
// accord, so that whoever takes it over sees what is shown and can press what a person could. What takes a security key
// is out of its reach.
//
// One thing it does itself (ADR-158): a sitting with the fallback key. While one is up, what the person types goes to
// KeySitting and not to the runtime, the page is the screen's own, and the one signature is made here.
#pragma once

#include "Drawing/FontSet.h"
#include "Drawing/Surface.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Ipc/CallEvent.h"
#include "Ipc/ChannelLink.h"
#include "Ipc/Frame.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"
#include "ScreenCore/KeySitting.h"
#include "ScreenCore/ShownPicture.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string_view>

namespace Neuron::ScreenCore
{

/// What the process ends with, beside Encoding::STATUS_SCREEN_CLOSED.
inline constexpr std::uint32_t EXIT_ASKED = 0; // asked to stop, or the launcher is gone
inline constexpr std::uint32_t EXIT_BAD_START = 1;
inline constexpr std::uint32_t EXIT_BROKEN_CONTRACT = 2;
inline constexpr std::uint32_t EXIT_CHANNEL_FAILED = 3;
inline constexpr std::uint32_t EXIT_NO_WINDOW = 4; // it can't be opened, or the platform took it away

inline constexpr std::string_view WINDOW_TITLE = "Neuron OS";

/// Two pictures on their way, with three lists each at their largest.
inline constexpr Ipc::Window PICTURE_WINDOW{
  .callCountMax = 4, .callBytesMax = 8 * std::uint64_t{Encoding::SHOWN_LIST_BYTES_MAX}, .answerBytesMax = 4096};
inline constexpr std::uint32_t INPUT_ANSWER_BYTES = 64;
/// What waits while the runtime takes no more. Beyond it nothing of it is said but that it is lost (AGENTS.md R16).
inline constexpr std::size_t WAITING_INPUTS_MAX = 256;

class ScreenProgram final : public Platform::Program
{
public:
  /// The port outlives the program.
  explicit ScreenProgram(Platform::Port& _port) noexcept;

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

  /// What the person has before them, or nothing yet. For a test that reads it as a person does.
  [[nodiscard]] const ShownPicture* OnScreen() const noexcept;

private:
  // ── The channels ──
  [[nodiscard]] std::optional<std::uint32_t> ServeRuntime(Ipc::ChannelLink& _runtime) noexcept;
  [[nodiscard]] std::optional<std::uint32_t> ServeLauncher(Ipc::ChannelLink& _launcher) noexcept;
  /// False when it is no call of the runtime's.
  [[nodiscard]] bool Take(Ipc::ChannelLink& _runtime, const Ipc::CallArrived& _arrived) noexcept;
  void Tell(const Encoding::ScreenInput& _input) noexcept;
  void SendInputs() noexcept;

  // ── The window ──
  void Hear(const Platform::Event& _event) noexcept;
  void OnWindow(const Platform::WindowChanged& _window) noexcept;
  void OnPointer(const Platform::PointerChanged& _pointer) noexcept;
  void OnText(char32_t _character) noexcept;
  /// Whether what the person types and presses is the sitting's, and whether it is nobody's: a sitting is up or its
  /// page is still before them, and the other is not.
  [[nodiscard]] bool IsSittingTyped() const noexcept;
  [[nodiscard]] bool IsBetweenPages() const noexcept;
  /// A page of the screen's own is to be up: a sitting's, or the one that says a sitting was closed.
  [[nodiscard]] bool IsOwnPageUp() const noexcept;
  /// Passes on what the sitting has to say, and draws its page anew.
  void AfterSitting() noexcept;
  /// Makes the picture anew for the window as it is now.
  void Compose() noexcept;
  void Show() noexcept;
  /// Notes since when the question on the screen can be read, once it is there.
  void NoteQuestion() noexcept;
  [[nodiscard]] bool IsQuestionReadable() const noexcept;

  [[nodiscard]] Platform::NextTurn Turn() noexcept;
  [[nodiscard]] Platform::NextTurn End(std::uint32_t _exitStatus) noexcept;

  Platform::Port& m_port;
  Drawing::FontSet m_fonts;
  std::optional<Ipc::ChannelLink> m_launcher;
  std::optional<Ipc::ChannelLink> m_runtime; // gone once the runtime's end is
  std::deque<Encoding::TakeInput> m_waiting;
  KeySitting m_sitting;
  std::deque<Encoding::ScreenToRuntime> m_said; // what came of a sitting, which goes before any input
  bool m_isWorkSeen = false;                    // the page that says the screen is at work is before the person
  bool m_isSittingClosed = false;               // the runtime took a sitting away while it was typed into

  std::optional<Platform::WindowId> m_window;
  WindowSize m_size;
  bool m_isVisible = false;
  bool m_hasFocus = false;
  bool m_isSurfaceTold = false;

  std::optional<Encoding::ShowPicture> m_asked; // the last picture that could be drawn, to draw it again
  std::optional<ShownPicture> m_next;           // to be drawn
  std::optional<ShownPicture> m_onItsWay;       // drawn, and the port has not said that it is there
  std::optional<ShownPicture> m_onScreen;       // what the person has before them, which input is said of
  std::optional<Drawing::Surface> m_surface;

  std::optional<Encoding::ScreenPlace> m_pointed; // the last place that was told
  struct ReadQuestion
  {
    std::uint64_t question = 0;
    std::uint64_t sinceNanoseconds = 0;
  };
  std::optional<ReadQuestion> m_read;
  std::optional<std::uint32_t> m_exitStatus;
};

} // namespace Neuron::ScreenCore
