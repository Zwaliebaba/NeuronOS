// ScreenCore/ScreenProgram.cpp
#include "pch.h"
#include "ScreenCore/ScreenProgram.h"

#include "Drawing/Color.h"
#include "Encoding/LauncherRecords.h"
#include "PCode/Outcome.h"
#include "ScreenCore/ShippedFonts.h"

#include <algorithm>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::ScreenCore
{
namespace
{

/// The launcher asks one thing, once, in a few bytes, and takes an empty answer.
constexpr Ipc::Window LAUNCHER_WINDOW{.callCountMax = 4, .callBytesMax = 4096, .answerBytesMax = 4096};

/// One notch of a wheel is 120, and moves what is seen by three lines of twenty units.
constexpr std::int32_t STEPS_PER_WHEEL_PART = 3 * 20 * Drawing::STEPS_PER_UNIT / 120;
constexpr std::int32_t WHEEL_PARTS_MAX = 120 * 100;

/// For a list that comes before the window has said how large it is.
constexpr WindowSize USUAL_WINDOW{.widthPixels = 1280, .heightPixels = 720, .dotsPerInch = 96};

/// What a closed connection ends the process with, if the process can't go on without it.
[[nodiscard]] std::uint32_t StatusOf(Ipc::CloseReason _reason) noexcept
{
  switch (_reason)
  {
  case Ipc::CloseReason::ClosedHere:
  case Ipc::CloseReason::OtherEndGone:
    return EXIT_ASKED;
  case Ipc::CloseReason::BrokenByOtherEnd:
    return EXIT_BROKEN_CONTRACT;
  case Ipc::CloseReason::ChannelFailed:
    break;
  }
  return EXIT_CHANNEL_FAILED;
}

[[nodiscard]] Encoding::ScreenButton ButtonOf(Platform::PointerButton _button) noexcept
{
  switch (_button)
  {
  case Platform::PointerButton::Secondary:
    return Encoding::ScreenButton::Secondary;
  case Platform::PointerButton::Middle:
    return Encoding::ScreenButton::Middle;
  case Platform::PointerButton::Primary:
  case Platform::PointerButton::None:
    break;
  }
  return Encoding::ScreenButton::Primary;
}

/// A Unicode scalar value, which is what the port promises, in UTF-8.
void AppendUtf8(std::vector<std::uint8_t>& _outText, char32_t _character) noexcept
{
  const auto value = static_cast<std::uint32_t>(_character);
  const auto follow = [&_outText, value](std::uint32_t _shift)
  { _outText.push_back(static_cast<std::uint8_t>(0x80u | ((value >> _shift) & 0x3Fu))); };
  if (value < 0x80)
  {
    _outText.push_back(static_cast<std::uint8_t>(value));
  }
  else if (value < 0x800)
  {
    _outText.push_back(static_cast<std::uint8_t>(0xC0u | (value >> 6u)));
    follow(0);
  }
  else if (value < 0x10000)
  {
    _outText.push_back(static_cast<std::uint8_t>(0xE0u | (value >> 12u)));
    follow(6);
    follow(0);
  }
  else
  {
    _outText.push_back(static_cast<std::uint8_t>(0xF0u | (value >> 18u)));
    follow(12);
    follow(6);
    follow(0);
  }
}

} // namespace

ScreenProgram::ScreenProgram(Platform::Port& _port) noexcept
  : m_port(_port),
    m_fonts(MakeShippedFonts()),
    m_sitting(_port)
{
}

const ShownPicture* ScreenProgram::OnScreen() const noexcept
{
  return m_onScreen ? &*m_onScreen : nullptr;
}

Platform::NextTurn ScreenProgram::Start() noexcept
{
  const auto channels = m_port.StartupChannels();
  const auto start = Encoding::ReadServiceStart(m_port.StartupBytes());
  if (!start || start->service != Encoding::InstallationProcess::Screen || start->channels.size() != channels.size())
  {
    return End(EXIT_BAD_START);
  }
  for (std::size_t index = 0; index < channels.size(); ++index)
  {
    if (start->channels[index] == Encoding::InstallationProcess::Launcher)
    {
      m_launcher.emplace(m_port, channels[index], LAUNCHER_WINDOW);
    }
    else if (start->channels[index] == Encoding::InstallationProcess::RuntimeService)
    {
      m_runtime.emplace(m_port, channels[index], PICTURE_WINDOW);
    }
  }
  if (channels.size() != 2 || !m_launcher || !m_runtime)
  {
    return End(EXIT_BAD_START);
  }
  const auto window = m_port.OpenWindow(WINDOW_TITLE);
  if (!window)
  {
    return End(EXIT_NO_WINDOW);
  }
  m_window = *window;
  return Turn();
}

Platform::NextTurn ScreenProgram::OnEvent(const Platform::Event& _event) noexcept
{
  if (std::holds_alternative<Platform::StopAsked>(_event) || !m_launcher)
  {
    return End(EXIT_ASKED);
  }
  static_cast<void>(m_launcher->Handle(_event));
  if (m_runtime)
  {
    static_cast<void>(m_runtime->Handle(_event));
  }
  Hear(_event);
  return Turn();
}

// ── The window ──

void ScreenProgram::Hear(const Platform::Event& _event) noexcept
{
  if (const auto* changed = std::get_if<Platform::WindowChanged>(&_event))
  {
    OnWindow(*changed);
  }
  else if (std::holds_alternative<Platform::WindowCloseAsked>(_event))
  {
    m_exitStatus = Encoding::STATUS_SCREEN_CLOSED;
  }
  else if (std::holds_alternative<Platform::WindowFailed>(_event))
  {
    m_exitStatus = EXIT_NO_WINDOW;
  }
  else if (std::holds_alternative<Platform::FrameShown>(_event))
  {
    if (m_onItsWay)
    {
      m_onScreen = std::move(m_onItsWay);
      m_onItsWay.reset();
      m_isWorkSeen = m_onScreen->IsSittingAtWork();
      NoteQuestion();
    }
  }
  else if (m_isSittingClosed && !IsBetweenPages())
  {
    // The runtime took the sitting away while the person typed. Their eyes are on the paper, so what they type goes
    // nowhere until they have done something that is no typing: a press of the pointer in this window.
    if (const auto* pointer = std::get_if<Platform::PointerChanged>(&_event);
        pointer != nullptr && pointer->action == Platform::PointerAction::Pressed && m_onScreen && m_onScreen->IsSittingClosed())
    {
      m_isSittingClosed = false;
      Compose();
    }
  }
  else if (IsBetweenPages())
  {
    // What is typed or pressed before the page it was meant for is there is nobody's. Above all, a line of the key that
    // is typed on after the sitting ended does not go to the runtime.
  }
  else if (IsSittingTyped())
  {
    if (const auto* key = std::get_if<Platform::KeyChanged>(&_event); key != nullptr && key->isDown)
    {
      if (key->key == Platform::Key::Backspace)
      {
        m_sitting.OnKey(SittingKey::Back);
      }
      else if (key->key == Platform::Key::Enter && !key->isRepeated)
      {
        m_sitting.OnKey(SittingKey::Enter);
      }
      else if (key->key == Platform::Key::Escape && !key->isRepeated)
      {
        m_sitting.OnKey(SittingKey::Escape);
      }
      AfterSitting();
    }
    else if (const auto* text = std::get_if<Platform::TextEntered>(&_event))
    {
      m_sitting.OnText(text->character);
      AfterSitting();
    }
  }
  else if (const auto* key = std::get_if<Platform::KeyChanged>(&_event))
  {
    if (key->isDown)
    {
      Tell(Encoding::KeyPressed{.key = static_cast<std::uint8_t>(key->key),
                                .hasShift = key->modifiers.shift,
                                .hasControl = key->modifiers.control,
                                .hasAlternate = key->modifiers.alternate,
                                .isRepeated = key->isRepeated});
    }
  }
  else if (const auto* text = std::get_if<Platform::TextEntered>(&_event))
  {
    OnText(text->character);
  }
  else if (const auto* pointer = std::get_if<Platform::PointerChanged>(&_event))
  {
    OnPointer(*pointer);
  }
  else if (const auto* wheel = std::get_if<Platform::WheelTurned>(&_event))
  {
    const auto steps = [](std::int32_t _parts) { return std::clamp(_parts, -WHEEL_PARTS_MAX, WHEEL_PARTS_MAX) * STEPS_PER_WHEEL_PART; };
    if (m_onScreen)
    {
      Tell(Encoding::Scrolled{
        .place = m_onScreen->PlaceAt({.x = wheel->x, .y = wheel->y}), .rightSteps = steps(wheel->right), .downSteps = steps(wheel->down)});
    }
  }
  else if (std::holds_alternative<Platform::InputLost>(_event))
  {
    Tell(Encoding::PressesLost{});
  }
}

void ScreenProgram::OnWindow(const Platform::WindowChanged& _window) noexcept
{
  const WindowSize size{.widthPixels = static_cast<std::int32_t>(_window.widthPixels),
                        .heightPixels = static_cast<std::int32_t>(_window.heightPixels),
                        .dotsPerInch = DrawableDotsPerInch(_window.dotsPerInch)};
  const bool isResized = size != m_size;
  m_size = size;
  m_isVisible = _window.isVisible;
  m_hasFocus = _window.hasFocus;
  m_isSurfaceTold = false;
  if (isResized)
  {
    Compose();
  }
  NoteQuestion();
}

void ScreenProgram::OnPointer(const Platform::PointerChanged& _pointer) noexcept
{
  if (!m_onScreen)
  {
    return;
  }
  const Encoding::ScreenPlace place =
    _pointer.action == Platform::PointerAction::Left ? Encoding::ScreenPlace{} : m_onScreen->PlaceAt({.x = _pointer.x, .y = _pointer.y});
  switch (_pointer.action)
  {
  case Platform::PointerAction::Pressed:
    Tell(Encoding::PointerPressed{.place = place, .button = ButtonOf(_pointer.button)});
    break;
  case Platform::PointerAction::Released:
    Tell(Encoding::PointerReleased{.place = place, .button = ButtonOf(_pointer.button)});
    break;
  case Platform::PointerAction::Moved:
  case Platform::PointerAction::Left:
    if (m_pointed != place)
    {
      m_pointed = place;
      Tell(Encoding::PointerMoved{.place = place});
    }
    break;
  }
}

void ScreenProgram::OnText(char32_t _character) noexcept
{
  std::vector<std::uint8_t> bytes;
  AppendUtf8(bytes, _character);
  // What is typed while the runtime takes nothing goes together, unless something else happened in between.
  if (!m_waiting.empty())
  {
    Encoding::TakeInput& last = m_waiting.back();
    auto* typed = std::get_if<Encoding::TextTyped>(&last.input);
    if (typed != nullptr && typed->text.size() + bytes.size() <= Encoding::TYPED_TEXT_BYTES_MAX && m_onScreen &&
        last.picture == m_onScreen->Number())
    {
      typed->text.insert(typed->text.end(), bytes.begin(), bytes.end());
      return;
    }
  }
  Tell(Encoding::TextTyped{.text = std::move(bytes)});
}

bool ScreenProgram::IsSittingTyped() const noexcept
{
  return m_sitting.IsUp() && !m_isSittingClosed && m_onScreen && m_onScreen->IsSitting() && !m_onScreen->IsSittingClosed();
}

bool ScreenProgram::IsOwnPageUp() const noexcept
{
  return m_sitting.IsUp() || m_isSittingClosed;
}

bool ScreenProgram::IsBetweenPages() const noexcept
{
  // The page that says a sitting was closed is another page than the sitting's.
  return IsOwnPageUp() != (m_onScreen && m_onScreen->IsSitting()) ||
         (m_onScreen && m_onScreen->IsSitting() && m_isSittingClosed != m_onScreen->IsSittingClosed());
}

void ScreenProgram::AfterSitting() noexcept
{
  while (auto event = m_sitting.NextEvent())
  {
    if (auto* opened = std::get_if<SittingOpened>(&*event))
    {
      if (!opened->group.keys.empty())
      {
        m_said.emplace_back(Encoding::FallbackKeyOpened{.algorithm = opened->group.keys.front().algorithm,
                                                        .publicKey = std::move(opened->group.keys.front().bytes)});
      }
    }
    else if (const auto* made = std::get_if<SittingNextMade>(&*event))
    {
      m_said.emplace_back(Encoding::NextFallbackKeyMade{.commitment = made->commitment});
    }
    else if (auto* signedBy = std::get_if<SittingSigned>(&*event))
    {
      m_said.emplace_back(Encoding::FallbackKeySigned{.record = std::move(signedBy->record)});
    }
    else
    {
      m_said.emplace_back(Encoding::FallbackKeyGivenUp{});
    }
  }
  Compose();
}

void ScreenProgram::Compose() noexcept
{
  if (m_size.widthPixels <= 0 || m_size.heightPixels <= 0)
  {
    m_next.reset();
    return;
  }
  // What strangers made is not read while a key is held here: an app's list waits until nothing is.
  const std::uint64_t number = m_asked ? m_asked->number : 0;
  auto made = m_isSittingClosed  ? ShownPicture::MakeSittingClosed(number, m_fonts, m_size)
              : m_sitting.IsUp() ? ShownPicture::MakeSitting(m_sitting.Shown(), number, m_fonts, m_size)
                                 : (m_asked ? ShownPicture::Make(*m_asked, m_fonts, m_size, m_sitting.HoldsAnything())
                                            : ShownPicture::MakeWaiting(m_fonts, m_size));
  if (!made && !IsOwnPageUp())
  {
    // A picture that was taken unread while the sitting's page was up, and breaks a rule.
    made = ShownPicture::MakeWaiting(m_fonts, m_size);
  }
  if (made)
  {
    m_next = std::move(made);
  }
}

void ScreenProgram::Show() noexcept
{
  if (!m_next || m_onItsWay || !m_window)
  {
    return;
  }
  if (!m_surface || m_surface->Bounds().right != m_size.widthPixels || m_surface->Bounds().bottom != m_size.heightPixels)
  {
    m_surface = Drawing::Surface::Make(m_size.widthPixels, m_size.heightPixels, {});
  }
  if (!m_surface)
  {
    return;
  }
  m_next->Paint(*m_surface);
  // A pixel is 0xFFRRGGBB in memory order of the machine, which on every one there is a build for is blue, green, red.
  const auto pixels = std::as_bytes(m_surface->Pixels());
  const auto width = static_cast<std::uint32_t>(m_size.widthPixels);
  const auto height = static_cast<std::uint32_t>(m_size.heightPixels);
  const Platform::Frame frame{.pixels = {reinterpret_cast<const std::uint8_t*>(pixels.data()), pixels.size()},
                              .widthPixels = width,
                              .heightPixels = height,
                              .rowBytes = std::uint64_t{width} * sizeof(std::uint32_t)};
  if (m_port.ShowFrame(*m_window, frame, {.left = 0, .top = 0, .widthPixels = width, .heightPixels = height}))
  {
    m_onItsWay = std::move(m_next);
    m_next.reset();
  }
}

void ScreenProgram::NoteQuestion() noexcept
{
  const auto question = m_onScreen && m_onScreen->IsQuestionWhole() && m_isVisible ? m_onScreen->Question() : std::nullopt;
  if (!question)
  {
    m_read.reset();
  }
  else if (!m_read || m_read->question != *question)
  {
    m_read = {.question = *question, .sinceNanoseconds = m_port.MonotonicNanoseconds()};
  }
}

bool ScreenProgram::IsQuestionReadable() const noexcept
{
  return m_read && m_port.MonotonicNanoseconds() - m_read->sinceNanoseconds >= Encoding::QUESTION_NANOSECONDS_MIN;
}

// ── The channels ──

void ScreenProgram::Tell(const Encoding::ScreenInput& _input) noexcept
{
  Encoding::TakeInput taken{.picture = m_onScreen ? m_onScreen->Number() : 0, .isQuestionReadable = IsQuestionReadable(), .input = _input};
  if (m_waiting.size() >= WAITING_INPUTS_MAX)
  {
    // A press without its release, or a word without its middle, is worse than none.
    m_waiting.clear();
    taken.input = Encoding::PressesLost{};
  }
  m_waiting.push_back(std::move(taken));
}

void ScreenProgram::SendInputs() noexcept
{
  if (!m_runtime)
  {
    m_waiting.clear();
    m_said.clear();
    return;
  }
  Ipc::ChannelLink& runtime = *m_runtime;
  while (!m_said.empty())
  {
    const auto record = Encoding::WriteScreenToRuntime(m_said.front());
    if (record)
    {
      const auto called = runtime.Calls().Call(*record, INPUT_ANSWER_BYTES, Ipc::NO_DEADLINE);
      if (!called && called.error() == Ipc::CallFault::Full)
      {
        return; // RoomAgain comes
      }
    }
    m_said.pop_front();
  }
  if (!m_isSurfaceTold && m_size.widthPixels > 0 && m_size.heightPixels > 0)
  {
    Encoding::SurfaceChanged room = RoomIn(m_size);
    room.isVisible = m_isVisible;
    room.isFocused = m_hasFocus;
    m_isSurfaceTold = true;
    Tell(room);
  }
  while (!m_waiting.empty())
  {
    const auto record = Encoding::WriteScreenToRuntime(m_waiting.front());
    if (record)
    {
      const auto called = runtime.Calls().Call(*record, INPUT_ANSWER_BYTES, Ipc::NO_DEADLINE);
      if (!called && called.error() == Ipc::CallFault::Full)
      {
        return; // RoomAgain comes
      }
    }
    m_waiting.pop_front();
  }
}

bool ScreenProgram::Take(Ipc::ChannelLink& _runtime, const Ipc::CallArrived& _arrived) noexcept
{
  auto request = Encoding::ReadRuntimeToScreen(_arrived.record);
  if (!request)
  {
    return false;
  }
  auto* picture = std::get_if<Encoding::ShowPicture>(&*request);
  if (picture == nullptr)
  {
    // About the fallback key. It is heard at once, and what comes of it is said when the person has typed.
    // Whichever call it is: if the sitting's page took typing or showed a key before it, and the sitting is no longer
    // up after it, the runtime took the page away, and the page that says so stays until the person presses (ADR-159).
    const bool wasTyped = m_sitting.IsUp() && !m_sitting.HasWork();
    if (const auto* open = std::get_if<Encoding::AskFallbackKey>(&*request))
    {
      m_sitting.Open(open->commitments);
    }
    else if (std::holds_alternative<Encoding::AskNextFallbackKey>(*request))
    {
      m_sitting.MakeNext();
    }
    else if (const auto* sign = std::get_if<Encoding::AskFallbackSignature>(&*request))
    {
      m_sitting.Sign(sign->name);
    }
    else
    {
      m_sitting.Forget();
    }
    // A sitting that is up again has its own page, and typing stays here.
    m_isSittingClosed = !m_sitting.IsUp() && (m_isSittingClosed || wasTyped);
    AfterSitting();
    auto heard = Encoding::WriteRuntimeToScreenAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::SittingHeard{}});
    if (!heard || !_runtime.Calls().Answer(_arrived.call, std::move(*heard)))
    {
      [[maybe_unused]] const auto refused = _runtime.Calls().Refuse(_arrived.call);
    }
    return true;
  }
  if (m_asked && picture->number <= m_asked->number)
  {
    return false;
  }
  const bool hasSize = m_size.widthPixels > 0 && m_size.heightPixels > 0;
  if (IsOwnPageUp())
  {
    // The sitting's page stays, and while a person types a key here no list is read, the runtime's neither. The record
    // is kept and made into a picture when the page goes.
    m_asked = std::move(*picture);
    auto taken = Encoding::WriteRuntimeToScreenAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::PictureShown{}});
    if (!taken || !_runtime.Calls().Answer(_arrived.call, std::move(*taken)))
    {
      [[maybe_unused]] const auto refused = _runtime.Calls().Refuse(_arrived.call);
    }
    return true;
  }
  // An app is not told that its list was left out for this: it broke no rule, and it is shown again once nothing is held.
  auto made = ShownPicture::Make(*picture, m_fonts, hasSize ? m_size : USUAL_WINDOW, m_sitting.HoldsAnything());
  Encoding::RuntimeToScreenAnswer answer{
    .outcome = PCode::Outcome::Rejected, .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::PictureRefused), .results = {}};
  if (made)
  {
    answer = {.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::PictureShown{.isAppLeftOut = made->IsAppLeftOut()}};
    m_asked = std::move(*picture);
    if (hasSize)
    {
      m_next = std::move(made);
    }
  }
  auto record = Encoding::WriteRuntimeToScreenAnswer(answer);
  if (!record || !_runtime.Calls().Answer(_arrived.call, std::move(*record)))
  {
    [[maybe_unused]] const auto refused = _runtime.Calls().Refuse(_arrived.call);
  }
  return true;
}

std::optional<std::uint32_t> ScreenProgram::ServeRuntime(Ipc::ChannelLink& _runtime) noexcept
{
  while (auto event = _runtime.Calls().NextEvent())
  {
    if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
    {
      if (!Take(_runtime, *arrived))
      {
        return EXIT_BROKEN_CONTRACT;
      }
    }
    else if (const auto* closed = std::get_if<Ipc::ConnectionClosed>(&*event))
    {
      // Gone is not broken. The launcher ends this process too when it ends the runtime, and until then what was last
      // shown stays.
      const std::uint32_t status = StatusOf(closed->reason);
      return status != EXIT_ASKED ? std::optional(status) : std::nullopt;
    }
    // What became of an input is not asked: the next picture says it.
  }
  return std::nullopt;
}

std::optional<std::uint32_t> ScreenProgram::ServeLauncher(Ipc::ChannelLink& _launcher) noexcept
{
  while (auto event = _launcher.Calls().NextEvent())
  {
    if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
    {
      const auto call = Encoding::ReadServiceCall(arrived->record);
      if (!call || !std::holds_alternative<Encoding::StopService>(*call))
      {
        return EXIT_BROKEN_CONTRACT;
      }
      // Nothing has to be finished first. The launcher goes by the process's end (ADR-045).
      [[maybe_unused]] const auto answered = _launcher.Calls().Answer(arrived->call, {});
      _launcher.SendWaiting();
      return EXIT_ASKED;
    }
    if (const auto* closed = std::get_if<Ipc::ConnectionClosed>(&*event))
    {
      return StatusOf(closed->reason);
    }
  }
  _launcher.SendWaiting();
  return std::nullopt;
}

Platform::NextTurn ScreenProgram::Turn() noexcept
{
  if (m_exitStatus)
  {
    return End(*m_exitStatus);
  }
  if (!m_launcher)
  {
    return End(EXIT_BROKEN_CONTRACT); // Start fails without it
  }
  Ipc::ChannelLink& launcher = *m_launcher;
  std::uint64_t deadlineNanoseconds = Platform::WAIT_FOREVER;
  if (m_runtime)
  {
    if (const auto status = ServeRuntime(*m_runtime))
    {
      return End(*status);
    }
  }
  if (m_runtime && m_runtime->Calls().IsClosed())
  {
    m_runtime.reset();
  }
  if (!m_runtime && m_sitting.HoldsAnything())
  {
    m_sitting.Forget(); // nobody is left to say it to
    AfterSitting();
  }
  // A key is made or a signature once the person has it before them that the screen is at work, or can't be shown it.
  if (m_sitting.HasWork() && (m_isWorkSeen || !m_isVisible || !m_window || m_size.widthPixels <= 0 || m_size.heightPixels <= 0))
  {
    m_sitting.Work();
    m_isWorkSeen = false;
    AfterSitting();
  }
  SendInputs();
  if (m_runtime)
  {
    m_runtime->SendWaiting();
    deadlineNanoseconds = m_runtime->Calls().NextDeadlineNanoseconds();
  }
  Show();
  if (const auto status = ServeLauncher(launcher))
  {
    return End(*status);
  }
  deadlineNanoseconds = std::min(deadlineNanoseconds, launcher.Calls().NextDeadlineNanoseconds());
  return {.deadlineNanoseconds = deadlineNanoseconds, .exitStatus = std::nullopt};
}

Platform::NextTurn ScreenProgram::End(std::uint32_t _exitStatus) noexcept
{
  if (m_window)
  {
    m_port.CloseWindow(*m_window);
    m_window.reset();
  }
  m_runtime.reset();
  m_launcher.reset();
  return {.deadlineNanoseconds = Platform::WAIT_FOREVER, .exitStatus = _exitStatus};
}

} // namespace Neuron::ScreenCore
