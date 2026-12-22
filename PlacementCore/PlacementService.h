// PlacementCore/PlacementService.h
//
// The placement scheduler's process (ADR-064; Design/Platform.md, "What NeuronCore is on a machine"). It is started
// with two channels: the launcher's, on which it is asked to stop (ADR-056), and the runtime's, on which it serves the
// one call of Encoding/RuntimePlacementCalls.h. It makes no call, keeps nothing from one call to the next and is
// granted nothing.
//
// The runtime's end closing does not end it: what becomes of this process then is the launcher's to say (ADR-056).
#pragma once

#include "Ipc/CallEvent.h"
#include "Ipc/ChannelLink.h"
#include "Ipc/Connection.h"
#include "Ipc/Frame.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"

#include <cstdint>
#include <optional>

namespace Neuron::PlacementCore
{

/// What the process ends with.
inline constexpr std::uint32_t EXIT_ASKED = 0; // asked to stop, or the launcher is gone
inline constexpr std::uint32_t EXIT_BAD_START = 1;
inline constexpr std::uint32_t EXIT_BROKEN_CONTRACT = 2;
inline constexpr std::uint32_t EXIT_CHANNEL_FAILED = 3;

/// What this end takes on for the runtime at once. A call is answered in the turn it arrives in, so the window only
/// bounds what may be on its way: 64 calls, each far larger than the largest hosting set a record holds.
inline constexpr Ipc::Window RUNTIME_WINDOW{
  .callCountMax = 64, .callBytesMax = std::uint64_t{4} << 20u, .answerBytesMax = std::uint64_t{4} << 20u};

/// The launcher asks one thing, once, in a few bytes, and takes an empty answer.
inline constexpr Ipc::Window LAUNCHER_WINDOW{.callCountMax = 4, .callBytesMax = 4096, .answerBytesMax = 4096};

class PlacementService final : public Platform::Program
{
public:
  /// The port outlives the service.
  explicit PlacementService(Platform::Port& _port) noexcept;

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

private:
  /// Takes what has happened on the runtime's channel. A status if the process is to end.
  [[nodiscard]] static std::optional<std::uint32_t> ServeRuntime(Ipc::ChannelLink& _runtime) noexcept;
  /// The same for the launcher's.
  [[nodiscard]] static std::optional<std::uint32_t> ServeLauncher(Ipc::ChannelLink& _launcher) noexcept;
  /// Answers one call of the runtime's. False if its record is none the runtime may send.
  [[nodiscard]] static bool Rank(Ipc::Connection& _calls, const Ipc::CallArrived& _arrived) noexcept;
  [[nodiscard]] Platform::NextTurn Turn() noexcept;
  [[nodiscard]] Platform::NextTurn End(std::uint32_t _exitStatus) noexcept;

  Platform::Port& m_port;
  std::optional<Ipc::ChannelLink> m_launcher;
  std::optional<Ipc::ChannelLink> m_runtime; // gone once the runtime's end is
};

} // namespace Neuron::PlacementCore
