// Tests/InstanceCoreTests/FakeRuntime.h
//
// A stand-in for the runtime, as a program: it starts an instance's process, makes the calls a test gives it, one after
// another, answers what the instance asks, and records both. It runs on the simulated port and on the real one.
#pragma once

#include "Encoding/RuntimeInstanceCalls.h"
#include "InstanceCore/InstanceProgram.h"
#include "Ipc/ChannelLink.h"
#include "Platform/Port.h"
#include "Platform/Program.h"
#include "Tools/Assembler/Assembler.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::InstanceCoreTests
{

/// The numbers the fake runtime gives the two handles the test component is handed.
inline constexpr std::uint64_t CONSOLE_HANDLE = 101;
inline constexpr std::uint64_t JOURNAL_HANDLE = 102;

/// The places of the test component's operations.
inline constexpr std::uint32_t RUN = 0;
inline constexpr std::uint32_t CRASH = 1;
inline constexpr std::uint32_t QUIT = 2;
inline constexpr std::uint32_t COUNT_DOWN = 3;
inline constexpr std::uint32_t SPIN = 4;
inline constexpr std::uint32_t BOOK = 5;
constexpr std::uint32_t LEND = 6;

/// The number of a token the runtime lends to the test component.
inline constexpr std::uint64_t TOKEN_HANDLE = 555;

// The component: it imports a console and a journal across a splittable link, and exports `Program`, with one
// operation for each thing a test looks at.
inline constexpr std::string_view APP_TEXT = R"pasm(
.version 1
.memory 1024
.frames 32
.interface Console fused import
  .operation Write write
    .param array 1 { u8*1 @0 }
.end
.interface Journal splittable import
  .operation Note write
    .param array 1 { u8*1 @0 }
.end
.interface Program fused export
  .operation Run write
    .export Run
  .operation Crash write
    .export Crash
  .operation Quit write
    .export Quit
  .operation CountDown write
    .export CountDown
  .operation Spin write
    .export Spin
  .operation Book write
    .export Book
  .operation Lend write
    .param value handle lend Token
    .export Lend
.end
.interface Token fused named
  .operation Use write
.end
.rodata
hello: .bytes "hello"
.function Run returns params 1 slots 5
    const32 s2, 1
    const32 s3, hello
    const32 s4, 5
    calli   s1, Console.Write
    ret     s1
.end
.function Crash returns params 1 slots 2
    stop    7
.end
.function Quit returns params 1 slots 2
    const32 s1, 3
    end     s1
.end
.function CountDown returns params 1 slots 2
    const32 s1, 3000000
top:
    addi64  s1, -1
    jnz     s1, top
    const32 s1, 1
    ret     s1
.end
.function Spin returns params 1 slots 2
top:
    jmp     top
.end
.function Book returns params 1 slots 6
    const32 s2, 2
    const32 s3, 100000000
    const32 s4, hello
    const32 s5, 5
    calli   s1, Journal.Note
    end     s1
.end
.function Lend returns params 2 slots 4
    mov     s3, s1
    calli   s2, Token.Use
    ret     s2
.end
)pasm";

/// What the fake runtime sends, and what came back.
struct Script
{
  struct Step
  {
    std::vector<std::uint8_t> record;
    bool isWaitedFor = true; // otherwise the next step is sent at once
  };

  std::vector<Step> steps;
  /// The answer to a call of the instance's, or none to leave it unanswered. Empty answers nothing.
  std::function<std::optional<Encoding::InstanceToRuntimeAnswer>(const Encoding::CallOut&)> serve;

  // What happened.
  std::vector<std::variant<Encoding::RuntimeToInstanceAnswer, Ipc::CallEnd>> answers; // in the order they came
  std::vector<Encoding::CallOut> calls;
  std::optional<std::uint32_t> instanceExit;
  bool hasTimedOut = false; // or could not answer
};

class FakeRuntime final : public Platform::Program
{
public:
  static constexpr std::uint64_t PATIENCE_NANOSECONDS = 30'000'000'000;

  FakeRuntime(Platform::Port& _port, Script& _script, std::string _installation) noexcept
    : m_port(_port),
      m_script(_script),
      m_installation(std::move(_installation))
  {
  }

  [[nodiscard]] Platform::NextTurn Start() noexcept override
  {
    const std::span<const std::uint8_t> name(reinterpret_cast<const std::uint8_t*>(m_installation.data()), m_installation.size());
    const auto pair = m_port.OpenInstallation(name)
                        ? m_port.CreateChannelPair()
                        : std::expected<Platform::ChannelPair, Platform::PortFault>(std::unexpected(Platform::PortFault::Invalid));
    if (!pair)
    {
      return {.exitStatus = 1u};
    }
    const Platform::ChannelId channel = pair->second;
    Platform::ProcessStart start{};
    start.program = InstanceCore::INSTANCE_PROGRAM_NAME;
    start.channels = {&channel, 1};
    if (!m_port.StartProcess(start))
    {
      return {.exitStatus = 1u};
    }
    constexpr Ipc::Window WINDOW{.callCountMax = 1,
                                 .callBytesMax = Encoding::SERVICE_RECORD_BYTES_MAX,
                                 .answerBytesMax = 4 * std::uint64_t{Encoding::SERVICE_RECORD_BYTES_MAX}};
    m_link = std::make_unique<Ipc::ChannelLink>(m_port, pair->first, WINDOW);
    m_givenUpAt = m_port.MonotonicNanoseconds() + PATIENCE_NANOSECONDS;
    SendSteps();
    return Next();
  }

  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
  {
    static_cast<void>(m_link->Handle(_event));
    while (auto event = m_link->Calls().NextEvent())
    {
      Take(*event);
    }
    if (const auto* ended = std::get_if<Platform::ProcessEnded>(&_event))
    {
      m_script.instanceExit = ended->exitStatus;
      return {.exitStatus = 0u};
    }
    if (m_port.MonotonicNanoseconds() >= m_givenUpAt)
    {
      m_script.hasTimedOut = true;
      return {.exitStatus = 1u};
    }
    SendSteps();
    if (m_script.answers.size() == m_script.steps.size())
    {
      // All answered. The instance ends when its channel closes.
      m_link->Close();
    }
    return Next();
  }

private:
  [[nodiscard]] Platform::NextTurn Next() noexcept
  {
    m_link->SendWaiting();
    return {.deadlineNanoseconds = std::min(m_givenUpAt, m_link->Calls().NextDeadlineNanoseconds())};
  }

  void SendSteps() noexcept
  {
    while (m_sentCount < m_script.steps.size() && (m_sentCount == m_script.answers.size() || !m_script.steps[m_sentCount - 1].isWaitedFor))
    {
      std::vector<std::uint8_t> record = m_script.steps[m_sentCount].record;
      if (!m_link->Calls().Call(std::move(record), static_cast<std::uint32_t>(Encoding::SERVICE_RECORD_BYTES_MAX), CallDeadline()))
      {
        return; // not open yet, or closed: tried again at the next event
      }
      ++m_sentCount;
    }
  }

  // A splittable operation is entered only with a deadline, so every call here carries one.
  [[nodiscard]] std::uint64_t CallDeadline() const noexcept
  {
    return m_port.MonotonicNanoseconds() + PATIENCE_NANOSECONDS;
  }

  void Take(Ipc::CallEvent& _event) noexcept
  {
    if (const auto* answer = std::get_if<Ipc::AnswerArrived>(&_event))
    {
      if (auto read = Encoding::ReadRuntimeToInstanceAnswer(answer->record))
      {
        m_script.answers.emplace_back(std::move(*read));
      }
    }
    else if (const auto* ended = std::get_if<Ipc::CallEnded>(&_event))
    {
      m_script.answers.emplace_back(ended->end);
    }
    else if (const auto* call = std::get_if<Ipc::CallArrived>(&_event))
    {
      const auto request = Encoding::ReadInstanceToRuntime(call->record);
      if (!request)
      {
        return;
      }
      const auto* out = std::get_if<Encoding::CallOut>(&*request);
      if (out == nullptr)
      {
        return;
      }
      m_script.calls.push_back(*out);
      if (!m_script.serve)
      {
        return;
      }
      if (const auto answer = m_script.serve(*out))
      {
        if (auto record = Encoding::WriteInstanceToRuntimeAnswer(*answer))
        {
          if (!m_link->Calls().Answer(call->call, std::move(*record)))
          {
            m_script.hasTimedOut = true; // the run has gone wrong, and the test fails
          }
        }
      }
    }
  }

  Platform::Port& m_port;
  Script& m_script;
  std::string m_installation;
  std::unique_ptr<Ipc::ChannelLink> m_link;
  std::size_t m_sentCount = 0;
  std::uint64_t m_givenUpAt = 0;
};

/// The test component's bytes.
inline std::vector<std::uint8_t> AppComponent()
{
  auto file = Assembler::Assemble(APP_TEXT);
  return file ? std::move(*file) : std::vector<std::uint8_t>{};
}

} // namespace Neuron::InstanceCoreTests
