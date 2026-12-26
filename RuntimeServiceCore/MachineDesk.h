// RuntimeServiceCore/MachineDesk.h
//
// What a person does at the screen of a machine that is no device of anyone's (ADR-125): join
// your devices by a code (ADR-076), let a device store its backup here, and stop that (ADR-131). It asks the broker's
// desks, one question at a time.
#pragma once

#include "Encoding/BackupDesk.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PairingRequest.h"
#include "Views/ShownWorkspace.h"
#include "Views/WorkspaceView.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace Neuron::RuntimeServiceCore
{

class MachineDesk
{
public:
  using OnBackup = std::function<void(const Encoding::OwnerAnswer&, const Encoding::BackupResult*)>;
  using OnPairing = std::function<void(const Encoding::OwnerAnswer&, const Encoding::PairingResult*)>;
  /// What it needs of its host, which outlives it.
  struct Host
  {
    std::function<void(const Encoding::BackupRequest&, OnBackup)> ask;
    std::function<void(const Encoding::PairingRequest&, OnPairing)> askPairing;
    std::function<bool()> isSeen;        // there is a screen here
    std::function<void()> askWhatThisIs; // the broker may be a device's by now
    std::function<std::uint64_t()> nowNanoseconds;
    std::function<void()> onChanged;
    std::function<void(std::string)> sayWrong;
    std::function<void(const Encoding::OwnerAnswer&)> sayRefused;
  };

  explicit MachineDesk(Host _host) noexcept;

  /// The broker said that this machine is no device. From here on there is something to show.
  void Begin() noexcept;
  /// It is a device after all.
  void Forget() noexcept;
  [[nodiscard]] const std::optional<Views::ShownMachine>& Shown() const noexcept;

  void Open() noexcept;
  void TypeCode(std::uint32_t _code) noexcept;
  void GiveRoom(std::uint64_t _bytes) noexcept;
  void End() noexcept;
  void StopServing(const Crypto::Hash256& _machine) noexcept;

  /// AskJoin, with the device's address, or AskJoinNear, which looks for it on the local network.
  void Join(const Encoding::PairingRequest& _asked) noexcept;
  void BringSecondNumber(std::uint32_t _number) noexcept;
  /// Stops showing it. The broker goes on until its five minutes are over, and joins nothing without the second number.
  void StopJoining() noexcept;
  /// The broker ends once it made them, and everything here starts again as another machine.
  void MakeNewKeys() noexcept;

  void OnTime() noexcept;
  /// Zero for none.
  [[nodiscard]] std::uint64_t NextNanoseconds() const noexcept;

private:
  void AskServed() noexcept;
  void Compare() noexcept;
  /// Brings the second number if there is one to bring, and otherwise asks how it stands.
  void GoOnJoining() noexcept;
  void TakeJoinState(const Encoding::JoinState& _state) noexcept;
  void SetStep(Views::ServingStep _step) noexcept;
  /// Whether an answer is about the introduction that is shown, and not about one before it.
  [[nodiscard]] bool IsStill(std::uint32_t _count) const noexcept;

  Host m_host;
  std::optional<Views::ShownMachine> m_shown;
  std::uint32_t m_count = 0;             // of introductions
  std::optional<std::uint32_t> m_code;   // as it was typed
  std::uint64_t m_atNanoseconds = 0;     // when the code is compared again
  std::uint64_t m_endsAtNanoseconds = 0; // when the number that is shown is good for nothing any more
  std::uint64_t m_listAtNanoseconds = 0; // when the list is asked for again: after no answer, or because it is looked at
  std::uint32_t m_joinCount = 0;
  std::optional<std::uint32_t> m_second; // the number typed here, and not taken yet
  bool m_isAskingJoin = false;
  bool m_isSecondUnanswered = false;     // nobody knows whether it was taken
  std::uint64_t m_joinAtNanoseconds = 0; // when it is asked again how the joining stands
};

} // namespace Neuron::RuntimeServiceCore
