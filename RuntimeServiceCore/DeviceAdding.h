// RuntimeServiceCore/DeviceAdding.h
//
// What a person does at a device to add a machine to their devices by a code (ADR-076, "Pairing by code"), up to the
// keys that a root key signs for. The machine's own part is in RuntimeServiceCore/MachineDesk.h.
#pragma once

#include "Encoding/OwnerRequest.h"
#include "Encoding/PairingRequest.h"
#include "Views/ShownWorkspace.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace Neuron::RuntimeServiceCore
{

class DeviceAdding
{
public:
  using OnAnswer = std::function<void(const Encoding::OwnerAnswer&, const Encoding::PairingResult*)>;
  /// What it needs of its host, which outlives it.
  struct Host
  {
    std::function<void(const Encoding::PairingRequest&, OnAnswer)> ask;
    std::function<std::uint64_t()> nowNanoseconds;
    std::function<void()> onChanged;
    std::function<void(std::string)> sayWrong;
    std::function<void(const Encoding::OwnerAnswer&)> sayRefused;
  };

  explicit DeviceAdding(Host _host) noexcept;

  [[nodiscard]] const std::optional<Views::ShownPairing>& Shown() const noexcept;

  void Open() noexcept;
  void TypeCode(std::uint32_t _code) noexcept;
  /// The keys that the code admitted, while no root key has signed for them.
  [[nodiscard]] const Encoding::AdmittedKeys* KeysToAdd() const noexcept;
  /// A root key signed for the keys that came with this second number.
  void OnAdded(std::uint32_t _confirmation) noexcept;
  void End() noexcept;

  void OnTime() noexcept;
  /// Zero for none.
  [[nodiscard]] std::uint64_t NextNanoseconds() const noexcept;

private:
  void Compare() noexcept;
  void SetStep(Views::PairingStep _step) noexcept;

  Host m_host;
  std::optional<Views::ShownPairing> m_shown;
  std::uint32_t m_count = 0; // of pairings, so that an answer about an earlier one is not taken for this one's
  std::uint32_t m_code = 0;
  std::uint64_t m_atNanoseconds = 0;     // when the code is compared again
  std::uint64_t m_endsAtNanoseconds = 0; // when the pairing is good for nothing any more
};

} // namespace Neuron::RuntimeServiceCore
