// Tools/FixtureCore/StandInProgram.h
//
// A TEST PROGRAM, and no part of NeuronCore. It stands in the runtime's place in a test installation and asks the
// identity broker's backup desk (Encoding/BackupDesk.h) what a person would ask at a screen, which no build has yet.
// After a recovery it goes on as that person would: it unlocks the recovery key and removes the lost devices.
// What it asks is left for it by the fixture tool (Tools/FixtureCore/StandInScript.h). Where a root key has to sign,
// it signs with the fixture's software root key, WHICH IS NO SECRET.
//
// The broker takes these questions from whatever holds the runtime's channel, also at a machine that has no identity,
// so nothing in the product is changed or left open for this: whoever may put a program in the runtime's place already
// holds the installation. Tests/SystemTests/RecoveryTests.cpp does the same by hand.
#pragma once

#include "Encoding/BackupDesk.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Ipc/ChannelLink.h"
#include "Platform/Program.h"
#include "Tools/FixtureCore/StandInScript.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Neuron::FixtureCore
{

enum class StandInExit : std::uint32_t
{
  Stopped = 0,
  BadStart = 2,
  NeighborLost = 3
};

class StandInProgram final : public Platform::Program
{
public:
  explicit StandInProgram(Platform::Port& _port) noexcept;

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

private:
  /// For the backup desk, or for the identity desk.
  using Question = std::variant<Encoding::BackupRequest, Encoding::IdentityRequest>;

  [[nodiscard]] Platform::NextTurn Turn() noexcept;
  [[nodiscard]] Platform::NextTurn End(StandInExit _exit) noexcept;
  void Say(std::string_view _what) noexcept;
  /// Says it once, until something else was said.
  void SayOnce(std::string_view _what) noexcept;
  void Send() noexcept;
  void OnScript(std::span<const std::uint8_t> _answer) noexcept;
  void OnBrokerAnswer(const Encoding::RuntimeToBrokerAnswer& _answer) noexcept;
  void OnResult(const Encoding::BackupResult& _result) noexcept;
  void OnBackupState(const Encoding::BackupState& _state) noexcept;
  void OnRecoveryState(const Encoding::RecoveryState& _state) noexcept;
  /// Unlocks the recovery key once it is known how much does not open here, and goes on when all of it does.
  void OnRecoveryKeyState(const Encoding::RecoveryKeyState& _state) noexcept;
  void OnIdentityResult(const Encoding::IdentityResult& _result) noexcept;
  /// Asks for the removal of the next lost device, with this one as its heir, or says that all is done.
  void RemoveNext() noexcept;
  /// What is asked next, and not before this much time has passed.
  void Ask(std::optional<Question> _question, std::uint64_t _afterNanoseconds) noexcept;
  void AskScripted(std::size_t _index) noexcept;

  Platform::Port& m_port;
  std::map<Encoding::InstallationProcess, std::unique_ptr<Ipc::ChannelLink>> m_links;
  StandInScript m_script; // empty until it is read
  bool m_isRead = false;
  std::optional<Question> m_next; // to be asked, once m_notBefore has come
  std::uint64_t m_notBefore = 0;
  std::optional<Ipc::OutgoingCallId> m_scriptCall;
  std::optional<Ipc::OutgoingCallId> m_brokerCall;
  std::size_t m_scripted = 0; // which of the script's requests is being asked
  std::uint64_t m_askedAgainAt = 0;
  bool m_hasBegun = false; // a recovery, in this process's life
  bool m_isBack = false;   // recovered, so a question that is refused is asked again as it is
  bool m_hasUnlocked = false;
  std::uint64_t m_countedUntil = 0;    // how long a count of nothing to open is not believed
  std::vector<Crypto::Hash256> m_lost; // the devices still to be removed
  bool m_hasEnded = false;             // nothing more is asked
  std::string m_said;
};

} // namespace Neuron::FixtureCore
