// BrokerCore/SecurityKeyAsker.h
//
// Puts one question at a time to a security key (ADR-146): has the launcher start the process that asks, sends it the
// question, takes one answer and ends it by closing its channel. A person has to find a key and touch it, so an answer
// takes up to two minutes, and nothing here waits for it.
#pragma once

#include "BrokerCore/Neighbor.h"
#include "BrokerCore/SecurityKeyQuestion.h"
#include "Encoding/LauncherRecords.h"
#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

namespace Neuron::BrokerCore
{

/// From the process's start until the question is over without an answer. The process gives up by itself a little earlier.
inline constexpr std::uint64_t SECURITY_KEY_ANSWER_NANOSECONDS = 125'000'000'000;
/// How long the launcher is asked again when it says that it is too soon, or that a process is still there. It covers the
/// wait after one question that wasn't answered: someone who gave up may well want to use their other key.
inline constexpr std::uint64_t SECURITY_KEY_PATIENCE_NANOSECONDS = 12'000'000'000;
inline constexpr std::uint64_t SECURITY_KEY_RETRY_NANOSECONDS = 250'000'000;

class SecurityKeyAsker
{
public:
  using OnResult = std::function<void(SecurityKeyResult&&)>;

  /// The port and the launcher's channel outlive it.
  SecurityKeyAsker(Platform::Port& _port, Neighbor& _launcher) noexcept;
  ~SecurityKeyAsker();
  SecurityKeyAsker(const SecurityKeyAsker&) = delete;
  SecurityKeyAsker& operator=(const SecurityKeyAsker&) = delete;
  SecurityKeyAsker(SecurityKeyAsker&&) = delete;
  SecurityKeyAsker& operator=(SecurityKeyAsker&&) = delete;

  /// Asks, and calls `_onResult` once, in a later turn. False, and it is never called, while another question is out or if
  /// this one is none.
  [[nodiscard]] bool Ask(SecurityKeyQuestion&& _question, OnResult&& _onResult) noexcept;
  /// Ends the question that is out, if there is one. Its result is GivenUp, and is told before this returns. Windows's
  /// window goes with the process, a moment later. A new question may be asked at once.
  void GiveUp() noexcept;
  [[nodiscard]] bool IsAsking() const noexcept;

  /// A channel that the launcher handed over. False if it is none of a question's: it is somebody else's then.
  [[nodiscard]] bool TakeChannel(const Platform::ChannelHandedIn& _handed) noexcept;
  void Handle(const Platform::Event& _event) noexcept;
  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

private:
  struct Asked
  {
    SecurityKeyQuestion question;
    OnResult onResult;
    std::uint64_t number = 0; // the label of its channel
    std::uint64_t patientUntilNanoseconds = 0;
    std::uint64_t deadlineNanoseconds = 0;
    std::optional<std::uint64_t> retryAtNanoseconds;
    std::optional<Platform::ChannelId> channel;
  };

  void CallLauncher(Asked& _asked) noexcept;
  void OnLauncherAnswer(std::uint64_t _number, const CallResult& _result) noexcept;
  void End(SecurityKeyResult&& _result) noexcept;

  Platform::Port& m_port;
  Neighbor& m_launcher;
  std::optional<Asked> m_asked;
  std::uint64_t m_lastNumber = 0; // each start has one of its own, a second try for the same question included
  std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};

} // namespace Neuron::BrokerCore
