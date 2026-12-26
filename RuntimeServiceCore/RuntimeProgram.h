// RuntimeServiceCore/RuntimeProgram.h
//
// The runtime's service as a process (Design/Platform.md, "What NeuronCore is on a machine"; ADR-060): a RuntimeCore
// joined to the channels the launcher gave it. It has one event at a time, hands the core what the event brought,
// sends what the core wants sent, and waits in no loop of its own.
//
// It is started with a ServiceStart record that names the launcher, the identity broker, the object store and the
// placement scheduler, with the launcher first (ADR-056), and the screen where a person sits (ADR-106). An instance's
// channel is handed in later under the instance's number.
#pragma once

#include "Ipc/ChannelLink.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"
#include "RuntimeServiceCore/RootKeys.h"
#include "RuntimeServiceCore/RuntimeCore.h"
#include "RuntimeServiceCore/WorkspaceHost.h"

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <utility>

namespace Neuron::RuntimeServiceCore
{

/// What the process ends with.
enum class RuntimeExit : std::uint32_t
{
  Stopped = 0,     // the launcher asked
  BadStart = 2,    // the startup bytes are no ServiceStart of the runtime's, or a channel is missing
  LauncherGone = 3 // the launcher's channel closed: nothing can start an instance any more
};

/// What the runtime takes on at once for each neighbor (Ipc/Frame.h, Window).
///
/// An instance makes one call out at a time and is asked one thing at a time. Each of its calls may be as large as any
/// record, and it leaves room for an answer as large as any record, because it does not know how large an answer an
/// interface can give (ADR-058). Twice that, so that a call that ended on one side and not yet on the other is not in
/// the way of the next.
inline constexpr Ipc::Window INSTANCE_WINDOW{.callCountMax = 2,
                                             .callBytesMax = 2 * std::uint64_t{Encoding::SERVICE_RECORD_BYTES_MAX},
                                             .answerBytesMax = 2 * std::uint64_t{Encoding::SERVICE_RECORD_BYTES_MAX}};
/// The broker hands over calls for the objects here. The core turns away what one object can't hold, so the count is
/// what bounds the rest.
inline constexpr Ipc::Window BROKER_WINDOW{.callCountMax = 64,
                                           .callBytesMax = 4 * std::uint64_t{Encoding::SERVICE_RECORD_BYTES_MAX},
                                           .answerBytesMax = 4 * std::uint64_t{Encoding::SERVICE_RECORD_BYTES_MAX}};
/// The store and the launcher only tell the runtime things, in small records with small answers.
inline constexpr Ipc::Window NOTICE_WINDOW{
  .callCountMax = 64, .callBytesMax = std::uint64_t{64} * 1024, .answerBytesMax = std::uint64_t{64} * 1024};
/// The screen says what the person does, in small records, and what comes too fast it holds back itself.
inline constexpr Ipc::Window SCREEN_WINDOW{
  .callCountMax = 64, .callBytesMax = std::uint64_t{256} * 1024, .answerBytesMax = std::uint64_t{64} * 1024};
/// Placement asks nothing.
inline constexpr Ipc::Window NO_CALLS{};

/// The room the runtime leaves for the answer to a call it makes.
inline constexpr std::uint32_t RECORD_ANSWER_BYTES = static_cast<std::uint32_t>(Encoding::SERVICE_RECORD_BYTES_MAX);
inline constexpr std::uint32_t PLACEMENT_ANSWER_BYTES = 64 * 1024;
inline constexpr std::uint32_t SCREEN_ANSWER_BYTES = 1024;

/// Calls that wait for room on one channel. One more ends as *busy*.
inline constexpr std::size_t WAITING_CALLS_MAX = 1024;

class RuntimeProgram final : public Platform::Program
{
public:
  /// `_rootKeys` outlives the program, and stands in for security keys. Without it the broker asks a security key (BrokerRootKeys.h).
  /// `_fallbackKeys` outlives it too, and is nothing until the process that holds the window can take a fallback key
  /// (FallbackKeys.h).
  explicit RuntimeProgram(Platform::Port& _port, const RuntimeSettings& _settings = {}, RootKeys* _rootKeys = nullptr,
                          FallbackKeys* _fallbackKeys = nullptr) noexcept;

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

  /// For a test that does what a person would on a screen, or asks why work went where it did. What it changes is carried
  /// out with the next event.
  [[nodiscard]] WorkspaceHost& Workspace() noexcept;
  [[nodiscard]] const RuntimeCore& Core() const noexcept;

private:
  using LinkKey = std::pair<Neighbor, std::uint64_t>; // for an instance its number, and zero otherwise

  struct Link
  {
    std::unique_ptr<Ipc::ChannelLink> link;
    std::deque<OutgoingCall> waiting;               // until there is room
    std::map<std::uint64_t, std::uint64_t> tags;    // of the calls that are out, by their number on this connection
    std::map<std::uint64_t, std::uint64_t> arrived; // the core's number of each call that is in hand, by its own here
  };

  struct Arrived
  {
    LinkKey key;
    Ipc::IncomingCallId call{};
  };

  [[nodiscard]] Moment Now() const noexcept;
  void AddLink(const LinkKey& _key, Platform::ChannelId _channel) noexcept;
  void DropLink(const LinkKey& _key) noexcept;
  [[nodiscard]] Platform::NextTurn EndTurn() noexcept;
  /// False once nothing more came of it.
  void HandleIntake(const Platform::Event& _event) noexcept;
  [[nodiscard]] bool TakeEvents() noexcept;
  [[nodiscard]] bool CarryOutputs() noexcept;
  /// Hands the core what the person did with an app's view. False when that was nothing.
  [[nodiscard]] bool CarryOutViews() noexcept;
  /// Hands an answer, or an end without one, to the core or to the workspace, whichever made the call.
  void TakeAnswer(std::uint64_t _tag, std::span<const std::uint8_t> _record) noexcept;
  void TakeEnd(std::uint64_t _tag, Ipc::CallEnd _end) noexcept;
  void Call(OutgoingCall _call) noexcept;
  void TryWaiting(Link& _link) noexcept;
  void Answer(const OutgoingAnswer& _answer) noexcept;

  Platform::Port& m_port;
  RuntimeCore m_core;
  WorkspaceHost m_workspace; // which a person at this device sees, where there is a screen
  std::map<LinkKey, Link> m_links;
  std::map<std::uint64_t, Arrived> m_arrived;
  std::uint64_t m_lastArrived = 0;
  bool m_isLauncherGone = false;

  /// The process that reads the package somebody brings, whose channel has the package on it and no calls (ADR-142).
  struct Intake
  {
    std::uint64_t process = 0;
    Platform::ChannelId channel{};
  };
  std::optional<Intake> m_intake;
  /// The broker or the store is gone, so the launcher ends every service (ADR-057). Until it does, the runtime hears
  /// only the launcher: a call that ended because its channel closed is no answer, and nothing rests on it.
  bool m_isEnding = false;
};

} // namespace Neuron::RuntimeServiceCore
