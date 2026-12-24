// BrokerCore/OutsideDesk.h
//
// The owner's desk for machines that are not yours, and for the regions a task is limited to (Encoding/OutsideDesk.h;
// ADR-093).
//
// Neither takes a root key. Knowing a machine lets nothing leave, since an export decision has to name it. A limit is
// signed by the device that decides the task, and one that lets more leave takes a fresh view.
#pragma once

#include "BrokerCore/OutsideMachines.h"
#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/OutsideDesk.h"
#include "Encoding/OwnerRequest.h"

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>

namespace Neuron::BrokerCore
{

class OutsideDesk
{
public:
  using OnAnswer = std::function<void(Encoding::OwnerAnswer&&)>;

  /// Both outlive this.
  OutsideDesk(ServingParts& _parts, OutsideMachines& _machines) noexcept;

  /// The machines the store kept. Called once, before anything is served.
  void Start(const Encoding::KnownMachines& _kept) noexcept;

  /// Answers an OutsideRequest once, when what it did is durable.
  void Serve(std::span<const std::uint8_t> _body, std::uint64_t _deadlineNanoseconds, OnAnswer&& _onAnswer) noexcept;

private:
  struct Asked
  {
    std::uint64_t deadlineNanoseconds = 0;
    OnAnswer onAnswer;
  };
  using AskedPtr = std::shared_ptr<Asked>;

  void Know(const AskedPtr& _asked, const Encoding::OutsideMachine& _machine) noexcept;
  void Forget(const AskedPtr& _asked, const Crypto::Hash256& _machine) noexcept;
  /// Has the store keep the list, and goes by it from then on.
  void Keep(const AskedPtr& _asked, Encoding::KnownMachines&& _known, const Encoding::OutsideResult& _result) noexcept;

  void Limit(const AskedPtr& _asked, const Encoding::AskLimitRegions& _limited) noexcept;
  /// The record that limits a task so, or none where the task is limited so already. Either why not, as a detail, or
  /// zero where a creation is missing.
  [[nodiscard]] std::expected<std::optional<Encoding::Credential>, std::uint32_t> JudgeLimit(const Encoding::AskLimitRegions& _limited,
                                                                                             const Crypto::Hash256& _salt) const noexcept;
  void Tell(const AskedPtr& _asked, const Crypto::Hash256& _task) noexcept;
  void SayLimit(const AskedPtr& _asked, const Crypto::Hash256& _task) noexcept;

  ServingParts& m_parts;
  OutsideMachines& m_machines;
  Encoding::KnownMachines m_known; // as the store keeps it, storage nodes included
  bool m_isKeeping = false;
};

} // namespace Neuron::BrokerCore
