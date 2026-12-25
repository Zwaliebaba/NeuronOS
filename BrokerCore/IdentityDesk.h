// BrokerCore/IdentityDesk.h
//
// What the person at the screen asks about their devices and root keys, and how the broker carries it out
// (Design/Identity.md, "Device lifecycle"; ADR-076).
//
// NOTHING THAT ARRIVES HERE IS BELIEVED. A request may come from a screen or a runtime that was taken over, so the desk
// does only what any device of yours may do alone, which is to suspend another, or what carries the signature of a root
// key, which the key log checks as it checks an event from another device. The broker holds no root key and signs no
// event that needs one: it makes the event's bytes, and whoever holds the key signs them and hands them back.
//
// A request may arrive twice. Suspending a device that this device has suspended already answers with the suspension
// that stands, and an event that is held already is held once.
#pragma once

#include "BrokerCore/ServingParts.h"
#include "Encoding/OwnerRequest.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>

namespace Neuron::BrokerCore
{

class IdentityDesk
{
public:
  using OnAnswer = std::function<void(Encoding::OwnerAnswer&&)>;

  /// The parts outlive the desk.
  explicit IdentityDesk(ServingParts& _parts) noexcept;

  IdentityDesk(const IdentityDesk&) = delete;
  IdentityDesk& operator=(const IdentityDesk&) = delete;

  /// Reads a request and carries it out. The answer is given once, now or after the store has answered.
  void Serve(std::span<const std::uint8_t> _body, std::uint64_t _deadlineNanoseconds, OnAnswer&& _onAnswer) noexcept;

  /// What a locked device serves of this desk (ADR-144): an event with its signatures is taken, judged by the log and
  /// kept by the store, which needs no key of the device. Everything else is answered with detail 86.
  void ServeLocked(std::span<const std::uint8_t> _body, OnAnswer&& _onAnswer) noexcept;

private:
  using OnHeirStart = std::function<void(std::optional<Encoding::ItemLink>&&)>;

  void Prepare(const Encoding::AskPrepare& _asked, OnAnswer&& _onAnswer) noexcept;
  /// The last link of a removed device's chain, at or below the cut, up to which this device's store holds every item
  /// (ADR-077). None when the store did not say.
  void FindHeirStart(const Crypto::Hash256& _removedDevice, const Encoding::ItemLink& _cut, OnHeirStart&& _onStart) noexcept;
  void PrepareWith(const Crypto::Hash256& _rootKey, Encoding::KeyEventBody&& _body, const OnAnswer& _onAnswer) const noexcept;
  void Submit(Encoding::AskSubmit&& _asked, OnAnswer&& _onAnswer) noexcept;
  void Suspend(const Encoding::AskSuspend& _asked, OnAnswer&& _onAnswer) noexcept;
  void ListDevices(const OnAnswer& _onAnswer) const noexcept;

  ServingParts& m_parts;
};

} // namespace Neuron::BrokerCore
