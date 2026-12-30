// RuntimeServiceCore/LockSeat.h
//
// What the runtime does about the lock of its device (ADR-144). While the device is locked it shows the lock page and
// carries what a person types there to the broker's desk for it. Once a person unlocked it, it tells the broker that
// somebody is at the screen, so that the broker does not lock it for nobody being there, and it asks the broker to
// lock it when the person says so. The runtime has no key while the device is locked, and decides nothing here.
#pragma once

#include "Encoding/LockDesk.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Views/ShownWorkspace.h"
#include "Views/TypedSecret.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace Neuron::RuntimeServiceCore
{

/// How long the runtime waits for the broker when a security key is asked to unlock: a little longer than the broker
/// waits for the key (BrokerCore/SecurityKeyAsker.h, 125 seconds), so that the broker's answer comes first. The broker
/// gives the question up when this has passed.
inline constexpr std::uint64_t SECURITY_KEY_UNLOCK_NANOSECONDS = 130'000'000'000;

class LockSeat
{
public:
  using OnLock = std::function<void(const Encoding::OwnerAnswer&, const Encoding::LockResult*)>;
  /// Whether the broker goes by it (Encoding::SeatTold), or nothing where it gave no answer.
  using OnSeat = std::function<void(std::optional<bool>)>;
  /// What it needs of its host, which outlives it.
  struct Host
  {
    std::function<void(const Encoding::LockRequest&, OnLock)> ask;
    std::function<void(Encoding::SeatState, OnSeat)> tellSeat;
    std::function<void()> askWhatThisIs; // the broker serves again
    std::function<std::uint64_t()> nowNanoseconds;
    std::function<void()> onChanged;
    std::function<void(std::string, bool)> say;
    std::function<void(const Encoding::OwnerAnswer&)> sayRefused;
  };

  explicit LockSeat(Host _host) noexcept;

  /// The broker said that this device is locked. From here on there is nothing else to show.
  void Begin() noexcept;
  /// The broker serves, so the device is not locked. Asks once whether it has a lock that a person opened.
  void Forget() noexcept;
  [[nodiscard]] const std::optional<Views::ShownLock>& Shown() const noexcept;
  [[nodiscard]] bool CanBeLocked() const noexcept;
  [[nodiscard]] bool HasLockOfATest() const noexcept;

  /// Tries one way in with what was typed, which is wiped here and where it came from.
  void Unlock(Encoding::DeviceLockKind _kind, Views::TypedSecret _typed) noexcept;
  /// Everything on this device ends when the broker takes it, this runtime too.
  void LockNow() noexcept;
  /// Somebody pressed or typed something.
  void OnInput() noexcept;

  void OnTime() noexcept;
  /// Zero for none.
  [[nodiscard]] std::uint64_t NextNanoseconds() const noexcept;

private:
  void AskState() noexcept;
  void TakeState(const Encoding::LockStateShown& _state) noexcept;

  Host m_host;
  std::optional<Views::ShownLock> m_shown;
  bool m_isStateKnown = false; // of a device that is not locked
  bool m_isAskingState = false;
  bool m_canBeLocked = false; // the broker said that it goes by the seat
  bool m_hasLockOfATest = false;
  std::uint64_t m_stateAtNanoseconds = 0; // when it is asked again, after no answer
  std::uint64_t m_toldAtNanoseconds = 0;  // when the broker was last told that somebody is here
  bool m_wasTold = false;
};

} // namespace Neuron::RuntimeServiceCore
