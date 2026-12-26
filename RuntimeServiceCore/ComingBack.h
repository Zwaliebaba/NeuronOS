// RuntimeServiceCore/ComingBack.h
//
// A machine that is no device of anyone's comes back as a device of an identity whose devices are all lost (ADR-083,
// ADR-131). The broker does it. This asks it, step by step, and says what a screen shows of it. The two signatures on
// the way are its host's to get: it hands out what is to be signed, and takes what came of it.
#pragma once

#include "Encoding/BackupDesk.h"
#include "Encoding/OwnerRequest.h"
#include "Views/ShownWorkspace.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

class ComingBack
{
public:
  using OnBackup = std::function<void(const Encoding::OwnerAnswer&, const Encoding::BackupResult*)>;
  /// What it needs of its host, which outlives it.
  struct Host
  {
    std::function<void(const Encoding::BackupRequest&, OnBackup)> ask;
    std::function<std::uint64_t()> nowNanoseconds;
    std::function<void()> onChanged;
    std::function<void(const Encoding::OwnerAnswer&)> sayRefused;
  };

  explicit ComingBack(Host _host) noexcept;

  /// Nothing until a person began it here.
  [[nodiscard]] const std::optional<Views::ShownComingBack>& Shown() const noexcept;

  void Begin(const Encoding::AskBeginRecovery& _asked) noexcept;
  /// The broker drops it, unless this machine is becoming the device already.
  void Stop() noexcept;
  /// This machine is a device after all.
  void Forget() noexcept;

  /// The permissions that a root key is to sign, while they wait for it. Else none.
  [[nodiscard]] const std::vector<std::vector<std::uint8_t>>& Permits() const noexcept;
  /// The names of the identity's root keys, by the word of the nodes. Nothing rests on it but which key is asked for.
  [[nodiscard]] const std::vector<Crypto::Hash256>& RootKeys() const noexcept;
  /// Which of those root keys is in this record of signatures. Whichever the person has may sign the permissions.
  [[nodiscard]] std::optional<Crypto::Hash256> SignerIn(std::span<const std::uint8_t> _signatures) const noexcept;
  /// `_permits` as they were handed out, each with the signatures of a root key over it.
  void Read(std::vector<Encoding::NodeShowPermit> _permits) noexcept;

  /// The event that adds this machine, while it waits for a signature. Else empty.
  [[nodiscard]] const std::vector<std::uint8_t>& AddDevice() const noexcept;
  /// The root key that signed the first permission, by which the broker makes the event. The event names it, so no other one can sign that.
  [[nodiscard]] const Crypto::Hash256& SignedWith() const noexcept;
  /// The identity that those permissions were for.
  [[nodiscard]] const Crypto::Hash256& Identity() const noexcept;
  void Become(Encoding::SignedRecord _addDevice) noexcept;

  void OnTime() noexcept;
  /// Zero for none.
  [[nodiscard]] std::uint64_t NextNanoseconds() const noexcept;

private:
  void Drop() noexcept;
  void AskHowItStands() noexcept;
  void AskForPermits() noexcept;
  void Take(const Encoding::RecoveryState& _state) noexcept;
  /// Whether an answer is about what is shown, and not about a try before it.
  [[nodiscard]] bool IsStill(std::uint32_t _count) const noexcept;
  void AskAgainAfter(std::uint64_t _nanoseconds) noexcept;

  Host m_host;
  std::optional<Views::ShownComingBack> m_shown;
  Encoding::AskBeginRecovery m_asked;
  std::vector<std::vector<std::uint8_t>> m_permits;
  std::vector<Crypto::Hash256> m_rootKeys;
  std::vector<std::uint8_t> m_addDevice;
  Crypto::Hash256 m_signedWith{};
  Crypto::Hash256 m_identity{};
  std::uint32_t m_count = 0;
  bool m_isBegun = false; // the broker may be at it, whatever is shown
  bool m_isAsking = false;
  std::uint64_t m_atNanoseconds = 0; // when it is asked again how it stands
};

} // namespace Neuron::RuntimeServiceCore
