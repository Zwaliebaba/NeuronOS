// InstanceCore/InstanceProgram.h
//
// What an instance's process runs (Design/Platform.md, "Confinement"; ADR-058): the memory of each component, the one
// channel to the runtime, and Runtime::Instance between them. The runtime starts it with StartInstance, enters it with
// EnterInstance, and serves what its components call (Encoding/RuntimeInstanceCalls.h).
//
// It holds nothing else and reaches nothing else (AGENTS.md R19, R26). Like every program it never waits: a call that
// runs long is run a budget of steps at a time, and between two of them the channel is read.
//
// The channel is the process's only one, handed to it when it started. What the runtime does that the contract does not
// allow ends the process: there is nothing an instance could do about a runtime that is broken.
#pragma once

#include "Encoding/RuntimeInstanceCalls.h"
#include "Ipc/ChannelLink.h"
#include "Platform/Port.h"
#include "Platform/Program.h"
#include "Runtime/Component.h"
#include "Runtime/Instance.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Neuron::InstanceCore
{

/// The program's name, as the launcher starts it (Platform/ProcessStart.h).
inline constexpr std::string_view INSTANCE_PROGRAM_NAME = "Instance";

/// How many steps an instance runs before the channel is looked at again. A few milliseconds' work.
inline constexpr std::uint64_t INSTANCE_STEPS_PER_TURN = std::uint64_t{1} << 20u;

/// What the runtime must take for one answer to a call an instance makes: an answer may be as large as any record
/// (ADR-058).
inline constexpr std::uint32_t INSTANCE_ANSWER_BYTES_MAX = static_cast<std::uint32_t>(Encoding::SERVICE_RECORD_BYTES_MAX);

/// Why the process ended.
enum class InstanceExit : std::uint32_t
{
  Closed = 0,        // the runtime closed the channel, or the platform asked the process to stop
  NoChannel = 1,     // it was not started with exactly one channel
  BrokenRuntime = 2, // the runtime sent what the contract does not allow
  ChannelFailed = 3  // the port could not send on the channel
};

class InstanceProgram final : public Platform::Program
{
public:
  /// The port outlives the program.
  explicit InstanceProgram(Platform::Port& _port) noexcept;

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

private:
  /// The call of the runtime's that is not answered yet.
  struct Served
  {
    Ipc::IncomingCallId call;
  };

  void Take(Ipc::CallEvent& _event) noexcept;
  void TakeCall(const Ipc::CallArrived& _call) noexcept;
  void TakeAnswer(const Ipc::AnswerArrived& _answer) noexcept;
  void TakeCallEnd(const Ipc::CallEnded& _ended) noexcept;

  void StartInstance(const Ipc::CallArrived& _call, const Encoding::StartInstance& _start) noexcept;
  void Enter(const Ipc::CallArrived& _call, const Encoding::EnterInstance& _entry) noexcept;

  /// Runs the instance for one turn's budget, and sends what it came to.
  void RunSlice() noexcept;
  /// Sends the call a component made of a provided interface to the runtime.
  void SendCallOut() noexcept;
  void Refuse(Encoding::ServiceDetail _detail) noexcept;
  void AnswerEntered(Encoding::InstanceEntered _entered) noexcept;
  void AnswerServed(const Encoding::RuntimeToInstanceAnswer& _answer) noexcept;
  void AnswerCall(PCode::Outcome _outcome, std::uint32_t _detail) noexcept;
  void Break() noexcept;

  [[nodiscard]] Platform::NextTurn Next() noexcept;

  Platform::Port& m_port;
  std::unique_ptr<Ipc::ChannelLink> m_link;
  std::vector<Runtime::Component> m_components; // the instance points into these, and into the port's regions
  std::unique_ptr<Runtime::Instance> m_instance;
  bool m_wasStarted = false; // StartInstance is taken once, however it ends
  std::optional<Served> m_served;
  std::optional<Ipc::OutgoingCallId> m_callOut;
  bool m_isRunnable = false;    // a call is in the instance, and it is waiting for nothing
  bool m_isCallWaiting = false; // the pending call has not been taken by the channel's window yet
  std::optional<InstanceExit> m_exit;
};

} // namespace Neuron::InstanceCore
