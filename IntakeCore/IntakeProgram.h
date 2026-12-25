// IntakeCore/IntakeProgram.h
//
// What Intake runs (ADR-142): it waits at the door for one program, takes one package from it, holds everything about it
// that can be held without running it, and passes it on to the runtime. It is started anew for every opening of the door,
// and is granted nothing: it has the door and a channel to the runtime. If what it reads takes it over, that is all there
// is to have.
#pragma once

#include "AppPackage/IntakeReport.h"
#include "AppPackage/PackageTransfer.h"
#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"
#include "Platform/Program.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace Neuron::IntakeCore
{

/// The program's name, as the launcher starts it (Platform/ProcessStart.h).
inline constexpr std::string_view INTAKE_PROGRAM_NAME = "Intake";

/// How long the door is open: for somebody to come, and for all that they bring.
inline constexpr std::uint64_t DOOR_OPEN_NANOSECONDS = 300'000'000'000;
/// How long whoever came has to read the one word they get.
inline constexpr std::uint64_t WORD_READ_NANOSECONDS = 2'000'000'000;

enum class IntakeExit : std::uint32_t
{
  Done = 0,       // the runtime was told how the door closed, or did not want to know
  NotStarted = 1, // it was not started with exactly the door and the channel to the runtime
  Failed = 2      // the platform's port
};

class IntakeProgram final : public Platform::Program
{
public:
  /// The port outlives the program. The first channel it was started with is the door, and the second the runtime's.
  explicit IntakeProgram(Platform::Port& _port) noexcept;

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

private:
  void OnPiece(std::span<const std::uint8_t> _message) noexcept;
  /// Says how the door closed: to the runtime, and in one word to whoever came. From then on nothing is taken from them.
  void Tell(AppPackage::DoorOutcome _outcome, std::optional<AppPackage::DoorWord> _word) noexcept;
  void LeaveDoor() noexcept;
  void OnTime() noexcept;
  /// Does what is left to do, and says when to go on, or that all is done.
  [[nodiscard]] Platform::NextTurn Next() noexcept;

  Platform::Port& m_port;
  Platform::ChannelId m_door{};
  Platform::ChannelId m_runtime{};
  std::uint64_t m_deadlineNanoseconds = 0; // of the door
  AppPackage::PackageReceiver m_receiver;
  std::optional<AppPackage::PackageSender> m_sender;
  bool m_isTold = false;
  bool m_isDoorOpen = true;
  bool m_isRuntimeThere = true;
};

} // namespace Neuron::IntakeCore
