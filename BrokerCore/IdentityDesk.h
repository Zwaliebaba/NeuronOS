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
//
// A switch to new root keys is prepared like any other event, and differently in three things (ADR-078): it is prepared
// while the identity is contested, since it is what ends the contest; the answer says what it would void, by the rules
// that will judge it; and it is taken only when every root key it names has signed it, so that somebody holds them.
#pragma once

#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Encoding/OwnerRequest.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>

namespace Neuron::BrokerCore
{

/// Whether an event may be prepared that makes this a root key. A public half looks no different on a page when it is
/// somebody else's, so it is one that stands in the past the event names, which only a switch has, or one that this
/// broker made on a security key. Where the keys are fixtures any is taken (ADR-146).
[[nodiscard]] bool MayBecomeRootKey(const Crypto::Hash256& _rootKey, std::span<const Crypto::Hash256> _standingInThePast, bool _isMadeHere,
                                    bool _hasFixtureKeys) noexcept;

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
  /// Takes a switch or a replacement of a root key that another device handed over (ADR-148), as one that sync brought:
  /// nobody at this device made it, so nobody here is asked to show the new root keys of a switch, and the rules decide
  /// between a replacement and the one that is held here (ADR-151). It counts by its signatures alone. Anything else is
  /// not taken here. `_onDone` is called once.
  void TakeCarried(Encoding::SignedRecord&& _event, std::function<void()>&& _onDone) noexcept;

private:
  using OnHeirStart = std::function<void(std::optional<Encoding::ItemLink>&&)>;

  void Prepare(const Encoding::AskPrepare& _asked, OnAnswer&& _onAnswer) noexcept;
  /// The last link of a removed device's chain, at or below the cut, up to which this device's store holds every item
  /// (ADR-077). None when the store did not say.
  void FindHeirStart(const Crypto::Hash256& _removedDevice, const Encoding::ItemLink& _cut, OnHeirStart&& _onStart) noexcept;
  void PrepareWith(const Crypto::Hash256& _rootKey, Encoding::KeyEventBody&& _body, const OnAnswer& _onAnswer) noexcept;
  /// A switch as the fallback key and a root key are to sign it, with what it would void (ADR-078).
  void PrepareSwitch(const Crypto::Hash256& _rootKey, const Encoding::SwitchWish& _wish, const OnAnswer& _onAnswer) noexcept;
  /// Whether this device could still sign, and every root key still approve, under a list of algorithms (ADR-079).
  [[nodiscard]] bool LeavesSigners(const Encoding::AcceptedAlgorithms& _algorithms) const noexcept;
  void Submit(Encoding::AskSubmit&& _asked, OnAnswer&& _onAnswer) noexcept;
  void SubmitSwitch(Encoding::AskSubmitSwitch&& _asked, OnAnswer&& _onAnswer) noexcept;
  /// Takes an event that was read already into the log, and has the store keep it.
  void Take(Encoding::SignedRecord&& _event, OnAnswer&& _onAnswer) noexcept;
  void ListEvents(const Encoding::AskEvents& _asked, const OnAnswer& _onAnswer) const noexcept;
  void Suspend(const Encoding::AskSuspend& _asked, OnAnswer&& _onAnswer) noexcept;
  void ListDevices(const OnAnswer& _onAnswer) const noexcept;

  ServingParts& m_parts;
};

} // namespace Neuron::BrokerCore
