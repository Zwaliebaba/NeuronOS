// RuntimeServiceCore/RecoveryKeyDesk.h
//
// What a person does at a home device with the recovery key (ADR-136, ADR-137): which root keys have a lock of its
// private half, opening it with one of them, and locking it for another. The private half never comes here. The secret
// that opens a lock does, from what signs with a root key to the broker. This desk wipes its own copy, and nobody wipes
// those in the record, in the call and in the channel that it goes by. So this road is for stand-ins alone.
#pragma once

#include "Encoding/BackupDesk.h"
#include "Encoding/OwnerRequest.h"
#include "RuntimeServiceCore/RootKeySigner.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

class RecoveryKeyDesk
{
public:
  using OnAnswer = std::function<void(const Encoding::OwnerAnswer&, const Encoding::BackupResult*)>;
  /// What it needs of its host, which outlives it.
  struct Host
  {
    std::function<void(const Encoding::BackupRequest&, OnAnswer)> ask;
    std::function<std::uint64_t()> nowNanoseconds;
    std::function<void()> onChanged;
    std::function<void()> onKeysFound;          // the broker can open more than before
    std::function<void(std::string, bool)> say; // and whether it is bad
    std::function<void(const Encoding::OwnerAnswer&)> sayRefused;
  };

  RecoveryKeyDesk(Host _host, RootKeySigner* _signer) noexcept;

  /// Nothing until it was asked, and on a device that is no home device.
  [[nodiscard]] const std::optional<Encoding::RecoveryKeyState>& Shown() const noexcept;

  /// Asks how it stands, now and again until `Rest`.
  void Begin() noexcept;
  void Rest() noexcept;

  /// The person said yes to each of these.
  void Open(const Crypto::Hash256& _rootKey) noexcept;
  void Lock(const Crypto::Hash256& _rootKey) noexcept;
  void Close() noexcept;

  void OnTime() noexcept;
  /// Zero for none.
  [[nodiscard]] std::uint64_t NextNanoseconds() const noexcept;

private:
  void AskState() noexcept;
  void Take(const Encoding::RecoveryKeyState& _state) noexcept;
  /// Tries one lock of that root key after another, from the place on.
  void TryLock(const Crypto::Hash256& _rootKey, std::vector<Crypto::Hash256> _salts, std::size_t _place) noexcept;

  Host m_host;
  RootKeySigner* m_signer;
  std::optional<Encoding::RecoveryKeyState> m_shown;
  bool m_isWanted = false;
  bool m_isAsking = false;
  std::uint64_t m_atNanoseconds = 0; // when it is asked again
};

} // namespace Neuron::RuntimeServiceCore
