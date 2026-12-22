// Tests/ObjectStoreCoreTests/StoreClient.h
//
// The rest of an installation, as far as the object store knows it: one process that starts the store as the launcher
// does and then calls it as the identity broker and as the runtime, by a script.
#pragma once

#include "CppUnitTest.h"

#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Ipc/ChannelLink.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCoreTests
{

inline constexpr std::string_view INSTALLATION = "home";

/// One call to the store.
using Step = std::variant<Encoding::BrokerToStore, Encoding::RuntimeToStore>;
using Script = std::vector<Step>;

/// How a script is run.
struct ClientHabits
{
  /// Whether each call waits for the answer to the one before it. Otherwise the calls of one service that follow each
  /// other are made at once, and one that takes more than a frame may be overtaken on its way (ADR-044).
  bool waitsForEach = false;
  bool stopsAtEnd = false;
};

/// What the script's calls were answered, which outlives the machine that is switched off.
struct Progress
{
  std::vector<Encoding::BrokerToStoreAnswer> brokerAnswers;
  std::vector<Encoding::RuntimeToStoreAnswer> runtimeAnswers;
  std::size_t endedCount = 0; // calls that ended with no answer
  bool isStopAnswered = false;
  std::optional<std::uint32_t> storeExitStatus;

  [[nodiscard]] std::size_t AnsweredCount() const
  {
    return brokerAnswers.size() + runtimeAnswers.size();
  }
};

class StoreClient final : public Platform::Program
{
public:
  StoreClient(Platform::Port& _port, const Script& _script, Progress& _progress, const ClientHabits& _habits)
    : m_port(_port),
      m_script(_script),
      m_progress(_progress),
      m_habits(_habits)
  {
  }

  [[nodiscard]] Platform::NextTurn Start() noexcept override
  {
    using Encoding::InstallationProcess;
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    const std::span<const std::uint8_t> installation(reinterpret_cast<const std::uint8_t*>(INSTALLATION.data()), INSTALLATION.size());
    Assert::IsTrue(m_port.OpenInstallation(installation).has_value());
    std::array<Platform::ChannelId, 3> given{};
    for (std::size_t index = 0; index < given.size(); ++index)
    {
      const auto pair = m_port.CreateChannelPair();
      Assert::IsTrue(pair.has_value());
      m_links[index] = std::make_unique<Ipc::ChannelLink>(m_port, pair->first, Ipc::Window{});
      given[index] = pair->second;
    }
    const auto start = Encoding::WriteServiceStart(
      {.service = InstallationProcess::ObjectStore,
       .channels = {InstallationProcess::Launcher, InstallationProcess::Broker, InstallationProcess::RuntimeService},
       .ownAddress = {},
       .peerAddress = {}});
    Assert::IsTrue(start.has_value());
    const auto process =
      m_port.StartProcess({.program = "ObjectStore", .channels = given, .startupBytes = *start, .grants = {.storage = true}});
    Assert::IsTrue(process.has_value());
    return EndTurn();
  }

  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
  {
    if (const auto* ended = std::get_if<Platform::ProcessEnded>(&_event))
    {
      m_progress.storeExitStatus = ended->exitStatus;
    }
    for (const auto& link : m_links)
    {
      link->Handle(_event);
    }
    return EndTurn();
  }

private:
  static constexpr std::size_t LAUNCHER = 0;
  static constexpr std::size_t BROKER = 1;
  static constexpr std::size_t RUNTIME = 2;
  static constexpr std::uint32_t ANSWER_BYTES_MAX = std::uint32_t{1} << 20u;

  void TakeEvents() noexcept
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    for (std::size_t index = 0; index < m_links.size(); ++index)
    {
      while (const auto event = m_links[index]->Calls().NextEvent())
      {
        if (std::holds_alternative<Ipc::CallEnded>(*event))
        {
          ++m_progress.endedCount;
        }
        const auto* answered = std::get_if<Ipc::AnswerArrived>(&*event);
        if (answered == nullptr)
        {
          continue;
        }
        if (index == LAUNCHER)
        {
          m_progress.isStopAnswered = answered->record.empty();
          continue;
        }
        --m_openCount;
        if (index == BROKER)
        {
          auto answer = Encoding::ReadBrokerToStoreAnswer(answered->record);
          Assert::IsTrue(answer.has_value());
          m_progress.brokerAnswers.push_back(std::move(*answer));
        }
        else
        {
          auto answer = Encoding::ReadRuntimeToStoreAnswer(answered->record);
          Assert::IsTrue(answer.has_value());
          m_progress.runtimeAnswers.push_back(std::move(*answer));
        }
      }
    }
  }

  void MakeCalls() noexcept
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    for (; m_next != m_script.size(); ++m_next)
    {
      const Step& step = m_script[m_next];
      const std::size_t service = step.index() == 0 ? BROKER : RUNTIME;
      if (m_openCount != 0 && (service != m_lastService || m_habits.waitsForEach))
      {
        return;
      }
      const auto record = service == BROKER ? Encoding::WriteBrokerToStore(std::get<0>(step)) : Encoding::WriteRuntimeToStore(std::get<1>(step));
      Assert::IsTrue(record.has_value(), L"a call of the script could not be written");
      if (!m_links[service]->Calls().Call(*record, ANSWER_BYTES_MAX, Ipc::NO_DEADLINE))
      {
        return; // it has not said yet what it takes, or it is gone
      }
      m_lastService = service;
      ++m_openCount;
    }
    if (m_habits.stopsAtEnd && !m_isStopAsked && m_openCount == 0)
    {
      const auto stop = Encoding::WriteServiceCall(Encoding::StopService{});
      m_isStopAsked = m_links[LAUNCHER]->Calls().Call(*stop, 64, Ipc::NO_DEADLINE).has_value();
    }
  }

  [[nodiscard]] Platform::NextTurn EndTurn() noexcept
  {
    TakeEvents();
    MakeCalls();
    Platform::NextTurn next;
    for (const auto& link : m_links)
    {
      link->SendWaiting();
      next.deadlineNanoseconds = std::min(next.deadlineNanoseconds, link->Calls().NextDeadlineNanoseconds());
    }
    return next;
  }

  Platform::Port& m_port;
  const Script& m_script;
  Progress& m_progress;
  ClientHabits m_habits;
  std::array<std::unique_ptr<Ipc::ChannelLink>, 3> m_links;
  std::size_t m_next = 0;
  std::size_t m_openCount = 0;
  std::size_t m_lastService = LAUNCHER;
  bool m_isStopAsked = false;
};

} // namespace Neuron::ObjectStoreCoreTests
