// BrokerCore/LocalIdentity.h
//
// Everything this device knows of your identity and of its own place in it, together (ADR-050).
#pragma once

#include "BrokerCore/Authority.h"
#include "BrokerCore/ChainBook.h"
#include "BrokerCore/CredentialBook.h"
#include "BrokerCore/Creations.h"
#include "BrokerCore/KeyLog.h"
#include "BrokerCore/LogSyncs.h"
#include "BrokerCore/Signer.h"
#include "BrokerCore/KeyLock.h"
#include "BrokerCore/TrustedClock.h"
#include "BrokerCore/Unwrapper.h"
#include "Crypto/Hash256.h"
#include "Encoding/DeviceKeys.h"
#include "Platform/Port.h"
#include "Rules/Freshness.h"
#include "Rules/KeyEventLog.h"

#include <memory>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

/// R8: a public aggregate, so plain fields. Its parts refer to each other, so it stays where it was made.
struct LocalIdentity
{
  LocalIdentity(const Platform::Port& _port, const Crypto::Hash256& _identity, const std::optional<Encoding::TimeFloor>& _floor) noexcept
    : log(_identity),
      credentials(log),
      chains(log),
      clock(_port, _floor),
      authority(log, credentials, creations, chains, clock, orders)
  {
  }

  LocalIdentity(const LocalIdentity&) = delete;
  LocalIdentity& operator=(const LocalIdentity&) = delete;

  /// This device.
  [[nodiscard]] const Crypto::Hash256& Self() const noexcept
  {
    return signer != nullptr ? signer->Name().device : lockedSelf;
  }

  /// The other devices this one speaks with: yours, and neither removed nor suspended.
  [[nodiscard]] std::vector<Crypto::Hash256> PeerDevices() const noexcept
  {
    std::vector<Crypto::Hash256> peers = log.Members();
    std::erase_if(peers, [this](const Crypto::Hash256& _device) { return _device == Self() || !log.IsAccepted(_device); });
    return peers;
  }

  /// Whether this device's view of the log is fresh for a call from that device: it has read, within the freshness
  /// period, the key events of a device of yours that is not the caller (Design/Identity.md, "When a suspension bites").
  [[nodiscard]] bool IsViewFreshFor(const Crypto::Hash256& _caller) const noexcept
  {
    const std::vector<Rules::LogSync> readings = syncs.InSeconds();
    return !isReadOnly && Rules::IsViewFresh(log.Judged(), Self(), _caller, readings, clock.NowNanoseconds() / NANOSECONDS_PER_SECOND,
                                             FRESHNESS_NANOSECONDS / NANOSECONDS_PER_SECOND);
  }

  /// The same for what this device decides by itself, as when it renews what it gave: any other device of yours is a
  /// witness. A device that is the only one has nobody to hear from, and its view is fresh.
  [[nodiscard]] bool IsViewFresh() const noexcept
  {
    return !isReadOnly && (Rules::MemberCount(log.Judged()) <= 1 || IsViewFreshFor(Self()));
  }

  /// Whether a call from that device is accepted, as far as who calls goes. A privileged call grows authority or can't
  /// be undone, and is refused with ServiceDetail::ViewNotFresh where this is false and the caller is still yours.
  [[nodiscard]] bool IsCallerAccepted(const Crypto::Hash256& _caller, Rules::CallKind _kind) const noexcept
  {
    return Rules::IsCallerAccepted(log.Judged(), _caller, _kind, _kind == Rules::CallKind::Privileged && IsViewFreshFor(_caller));
  }

  KeyLog log;
  CredentialBook credentials;
  ChainBook chains;
  Creations creations;
  Orders orders;
  TrustedClock clock;
  LogSyncs syncs;
  Authority authority;
  /// The device came back from a backup that is not judged yet, or not verified, and only reads (ADR-083): it asks and
  /// answers no other device, decides nothing and sends nothing. BrokerCore/Restoring.h sets it.
  bool isReadOnly = false;
  /// Its keys lie open in the store, or under a lock that anybody opens, which only fixture keys do (ADR-076, ADR-144).
  bool hasFixtureKeys = false;
  KeyLock lock; // what the store keeps its keys under (BrokerCore/KeyLock.h)
  /// The device, where its keys are under a lock that is shut (ADR-144). Such an identity has no signer and no
  /// unwrapper: it judges what sync brings, by the log, and signs and opens nothing.
  Crypto::Hash256 lockedSelf{};
  std::unique_ptr<Signer> signer;       // there once the identity has been read whole
  std::unique_ptr<Unwrapper> unwrapper; // and so is this
};

} // namespace Neuron::BrokerCore
