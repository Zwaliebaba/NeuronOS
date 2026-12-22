// Tests/ObjectStoreCoreTests/StoreClient.h
//
// The rest of an installation, as far as the object store knows it: one process that starts the store as the launcher
// does and then calls it as the identity broker and as the runtime, by a script.
#pragma once

#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Ipc/ChannelLink.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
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
  bool isStopAnswered = false;
  bool isBroken = false; // the client could not do its part, or was answered what does not read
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
    const std::span<const std::uint8_t> installation(reinterpret_cast<const std::uint8_t*>(INSTALLATION.data()), INSTALLATION.size());
    if (!m_port.OpenInstallation(installation))
    {
      return GiveUp();
    }
    std::array<Platform::ChannelId, 3> given{};
    for (std::size_t index = 0; index < given.size(); ++index)
    {
      const auto pair = m_port.CreateChannelPair();
      if (!pair)
      {
        return GiveUp();
      }
      m_links[index] = std::make_unique<Ipc::ChannelLink>(m_port, pair->first, Ipc::Window{});
      given[index] = pair->second;
    }
    const auto start = Encoding::WriteServiceStart(
      {.service = InstallationProcess::ObjectStore,
       .channels = {InstallationProcess::Launcher, InstallationProcess::Broker, InstallationProcess::RuntimeService},
       .ownAddress = {},
       .peerAddress = {}});
    if (!start || !m_port.StartProcess({.program = "ObjectStore", .channels = given, .startupBytes = *start, .grants = {.storage = true}}))
    {
      return GiveUp();
    }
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

  [[nodiscard]] Platform::NextTurn GiveUp() noexcept
  {
    m_progress.isBroken = true;
    return {.exitStatus = 1};
  }

  template <class Answer> void Take(std::expected<Answer, Encoding::EncodingFault> _answer, std::vector<Answer>& _outAnswers) noexcept
  {
    m_progress.isBroken = m_progress.isBroken || !_answer;
    if (_answer)
    {
      _outAnswers.push_back(std::move(*_answer));
    }
  }

  void TakeEvents() noexcept
  {
    for (std::size_t index = 0; index < m_links.size(); ++index)
    {
      while (const auto event = m_links[index]->Calls().NextEvent())
      {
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
          Take(Encoding::ReadBrokerToStoreAnswer(answered->record), m_progress.brokerAnswers);
        }
        else
        {
          Take(Encoding::ReadRuntimeToStoreAnswer(answered->record), m_progress.runtimeAnswers);
        }
      }
    }
  }

  void MakeCalls() noexcept
  {
    for (; m_next != m_script.size(); ++m_next)
    {
      const Step& step = m_script[m_next];
      const std::size_t service = step.index() == 0 ? BROKER : RUNTIME;
      if (m_openCount != 0 && (service != m_lastService || m_habits.waitsForEach))
      {
        return;
      }
      const auto* toStore = std::get_if<Encoding::BrokerToStore>(&step);
      const auto record = toStore != nullptr ? Encoding::WriteBrokerToStore(*toStore)
                                             : Encoding::WriteRuntimeToStore(*std::get_if<Encoding::RuntimeToStore>(&step));
      if (!record)
      {
        m_progress.isBroken = true; // the script has a call that can't be written
        return;
      }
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
      m_isStopAsked = stop && m_links[LAUNCHER]->Calls().Call(*stop, 64, Ipc::NO_DEADLINE).has_value();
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
