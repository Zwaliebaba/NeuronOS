// BrokerCore/ServingParts.h
//
// What the parts of the broker that serve calls have in common (ADR-050), and how they answer.
#pragma once

#include "BrokerCore/Authority.h"
#include "BrokerCore/CheckRunner.h"
#include "BrokerCore/Committer.h"
#include "BrokerCore/DeviceWatch.h"
#include "BrokerCore/IdentityView.h"
#include "BrokerCore/LocalIdentity.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/PeerSessions.h"
#include "BrokerCore/PreparedRecords.h"
#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Credentials.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/ServiceAnswer.h"
#include "Ipc/CallEvent.h"
#include "PCode/Outcome.h"
#include "Platform/Port.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>

namespace Neuron::BrokerCore
{

/// R8: a public aggregate, so plain fields. The broker owns all of it, and it outlives every part that serves calls.
class AuditLog;
class EpochKeys;
class Outside;

/// R8: a public aggregate, so plain fields. The broker owns all of it, and it outlives every part that serves calls.
class RecoveryKey;
class Restoring;
class SecurityKeyDesk;

struct ServingParts
{
  Platform::Port& port;
  Neighbor& store;
  Neighbor& runtime;
  Neighbor* gate = nullptr; // where the parts stand in a whole broker. A part that is tested alone has none
  LocalIdentity& identity;
  Committer& committer;
  CheckRunner& checks;
  PeerSessions& sessions;
  DeviceWatch& watch;
  IdentityView& view;
  Restoring* restoring = nullptr;                           // set once it is made: a device that came back from a backup
  RecoveryKey* recoveryKey = nullptr;                       // set once it is made: the recovery key's private half, when it is open
  EpochKeys* epochs = nullptr;                              // set once it is made, which takes the parts
  AuditLog* audit = nullptr;                                // set once it is made: what agents use here is noted in it
  Outside* outside = nullptr;                               // the way to machines that are not yours (BrokerCore/Outside.h)
  SecurityKeyDesk* securityKeys = nullptr;                  // set once it is made: the root keys that are security keys
  PreparedRecords prepared{};                               // what a root key may be asked to sign
  KeyLog::SpentEvents droppingKeyEvents{};                  // what the commit under way has the store drop
  std::vector<Encoding::SignedRecord> returningKeyEvents{}; // or hold again, from the shelf (ADR-148)
  std::vector<KeyLog::Shelf> keepingShelves{};              // or keep of the shelf
  std::optional<Encoding::StateHeirs> stated{};             // what the store was told last (StateHeirs)
  bool isRenewingKey = false;                               // a new working key is being made and kept (BrokerCore/KeyRenewal.h)
  bool hasNewKey = false;                                   // and it is kept: the broker ends, and starts again under it
  bool keepsStandingKey = false;                            // a person opened this device's lock since the start (ADR-144)
  bool hasEnded = false; // what these parts served is over while the broker goes on: they judge and state no more
};

/// How a check's refusal reads to whoever asked: a PCode::Detail where the app is meant, and else a ServiceDetail.
[[nodiscard]] std::uint32_t DetailOf(Refusal _refusal) noexcept;
[[nodiscard]] constexpr std::uint32_t DetailOf(PCode::Detail _detail) noexcept
{
  return static_cast<std::uint32_t>(_detail);
}
[[nodiscard]] constexpr std::uint32_t DetailOf(Encoding::ServiceDetail _detail) noexcept
{
  return static_cast<std::uint32_t>(_detail);
}

/// An answer that leaves the caller's room is answered without its results. One whose effect was done then says that it
/// needs checking, and never that nothing happened.
void Answer(Neighbor& _runtime, Ipc::IncomingCallId _call, const Encoding::RuntimeToBrokerAnswer& _answer) noexcept;
void Answer(Neighbor& _store, Ipc::IncomingCallId _call, const Encoding::StoreToBrokerAnswer& _answer) noexcept;

/// Whether something of these objects may be sent to a device (Design/Execution.md, "Egress"; Design/ActiveObjects.md,
/// "Nodes"). The device is one of yours, neither removed nor suspended, and a node is sent only what is hosted on it.
[[nodiscard]] std::expected<void, Refusal> CheckEgress(const LocalIdentity& _identity, const Crypto::Hash256& _device,
                                                       std::span<const Crypto::Hash256> _objects) noexcept;

/// Takes credentials into the book, and has the store keep those that are new. Nobody waits for that: what is lost in a
/// crash is offered again by whoever has a use for it.
[[nodiscard]] std::vector<Encoding::RecordVerdict> TakeCredentials(ServingParts& _parts,
                                                                   const Encoding::Credentials& _credentials) noexcept;
/// Has the store keep credentials that the book took and did not hold before. They take no place on the chain.
void KeepCredentials(ServingParts& _parts, Encoding::Credentials&& _added) noexcept;

/// What follows at once when the key log holds other events than before, and before anything else is served: from here
/// on a suspended device is refused, and what the runtime has judged is judged again.
void OnKeyLogChanged(ServingParts& _parts) noexcept;

/// Tells the store which device it is on (ADR-117) and every heir there is as the log is judged now (ADR-077), where that
/// is not what it was told last. The store keeps it in memory only, so it is told at each start, before any other call that the store
/// could answer from an object's heads. Nobody waits for the answer: the calls of one channel are served in order.
void StateHeirs(ServingParts& _parts) noexcept;

/// Has the store drop the key events that the rules leave out (ADR-033). Called once the log was judged: at the start and
/// after the store showed events. Nobody waits for it. If the store does not hold yet what was taken since, it drops
/// nothing, and the same events are named again the next time.
void DropSpentKeyEvents(ServingParts& _parts) noexcept;
/// Has the store hold every event that came back from the shelf, before anything that rests on one is committed: the
/// store takes no key event whose rests-on it does not hold (ADR-033). Then says whether it holds them all. Where
/// nothing came back, it says so at once.
void HoldReturnedKeyEvents(ServingParts& _parts, std::function<void(bool)>&& _then) noexcept;

} // namespace Neuron::BrokerCore
