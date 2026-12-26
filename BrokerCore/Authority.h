// BrokerCore/Authority.h
//
// Who may do what (Design/Identity.md, "Capabilities"; Design/ActiveObjects.md, "Authority"; ADR-050). Each check goes
// from a capability back to a device of yours, through every token and hosting decision between, and refuses what it
// can't check: a caveat of any kind, a token for a component. An agent holds no token. What it may do is all in the one
// delegation that the deciding device of its task gave it (ADR-090).
//
// Two questions look alike and are not. Whether a call may be made now goes by the clock and by every suspension that is
// known. Whether a change counts is judged alike on every device and at any time, so it goes by the position the change
// cites and by nothing else (AGENTS.md R25).
#pragma once

#include "BrokerCore/ChainBook.h"
#include "BrokerCore/CredentialBook.h"
#include "BrokerCore/Creations.h"
#include "BrokerCore/KeyLog.h"
#include "BrokerCore/Orders.h"
#include "BrokerCore/TrustedClock.h"
#include "Crypto/Hash256.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/Approval.h"
#include "Encoding/CallRecord.h"
#include "Encoding/Change.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/Token.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// How many times a capability may have been handed on (AGENTS.md R16).
inline constexpr std::size_t DELEGATION_DEPTH_MAX = 16;

/// How long one touch may let a node host at most. Its value is open (ADR-086): long compared with a hosting decision, so
/// that you are not asked at every renewal, and short enough that what you forgot ends by itself.
inline constexpr std::uint64_t HOSTING_APPROVAL_NANOSECONDS_MAX = NANOSECONDS_PER_SECOND * 3600 * 24 * 90;

/// How long one delegation to an agent may last before it has to be renewed, and so for how long an agent goes on that was
/// stopped, on a device that hears nothing. And how far ahead you may let one work (ADR-090).
inline constexpr std::uint64_t AGENT_DELEGATION_NANOSECONDS_MAX = NANOSECONDS_PER_SECOND * 3600 * 24;
inline constexpr std::uint64_t AGENT_SCOPE_NANOSECONDS_MAX = HOSTING_APPROVAL_NANOSECONDS_MAX;

/// Why a check refused. The first two are not final: more of the log, the chains or the store settles them.
enum class Refusal : std::uint8_t
{
  CreationMissing, // Creations::TakeMissing says which
  NotHeld,         // something that is cited is not here
  Invalid,
  Expired,
  Revoked, // what it rests on was given by a device that is suspended or removed, by a root key that is, or was withdrawn
  NotAHost,
  NotApproved // a node may not host it without an approval by a root key, and this names none that covers it
};

class Authority
{
public:
  /// What it looks at outlives it.
  Authority(const KeyLog& _log, const CredentialBook& _credentials, Creations& _creations, const ChainBook& _chains,
            const TrustedClock& _clock, Orders& _orders) noexcept;

  /// Whether a holder that acts on `_device` has a capability now, and with which rights.
  [[nodiscard]] std::expected<Encoding::GrantedCapability, Refusal> FindGrant(const Encoding::Principal& _holder,
                                                                              const Crypto::Hash256& _device,
                                                                              const Encoding::RemoteCapability& _capability) const noexcept;

  /// A capability that is handed to an active object, or back to a caller, on `_device`. It names a token whose holder is
  /// already the one it is handed to. The hosting decision is that device's own, and is filled in. An object of another task than
  /// `_callee` is refused (Design/Execution.md, "Egress").
  [[nodiscard]] std::expected<Encoding::GrantedCapability, Refusal> FindPassedGrant(const Encoding::Principal& _receiver,
                                                                                    const Crypto::Hash256& _device,
                                                                                    const Encoding::RemoteCapability& _capability,
                                                                                    const Crypto::Hash256& _callee) const noexcept;
  /// The same for all that one call or answer hands over. They are all looked at before a creation is said to be missing,
  /// so that one round of a check fetches for every one: a call may hand over far more than a check has rounds.
  [[nodiscard]] std::expected<std::vector<Encoding::GrantedCapability>, Refusal>
  FindPassedGrants(const Encoding::Principal& _receiver, const Crypto::Hash256& _device,
                   std::span<const Encoding::RemoteCapability> _capabilities, const Crypto::Hash256& _callee) const noexcept;

  /// The name of a hosting decision by which a device may act for an object now: of several, the one that lasts longest.
  [[nodiscard]] std::expected<Crypto::Hash256, Refusal> FindHosting(const Crypto::Hash256& _object,
                                                                    const Crypto::Hash256& _device) const noexcept;

  /// How far a hosting decision lets the object be shared with its host: with its content while the decision is in force,
  /// and withheld once it no longer is. Refused when it never was one.
  [[nodiscard]] std::expected<Encoding::ScopeReach, Refusal> ReachOf(const Crypto::Hash256& _decision) const noexcept;

  /// Whether a hosting decision that nobody holds yet would count now. Whoever is about to sign one asks this, so it is
  /// held to what everybody else will check.
  [[nodiscard]] std::expected<void, Refusal> CheckHosting(const Encoding::HostingDecision& _decision) const noexcept;

  /// Whether an approval counts now: its root key and its device do, it has not ended and nobody ended it, and that
  /// device still decides the task.
  [[nodiscard]] std::expected<void, Refusal> CheckApproval(const Crypto::Hash256& _approval) const noexcept;
  /// The same for one that nobody holds yet, before anything is signed.
  [[nodiscard]] std::expected<void, Refusal> CheckApproval(const Encoding::Approval& _approval) const noexcept;
  /// Whether it would count now if the root key it rests on were in force: what stops when that key is replaced, and what
  /// waits for another approval once it was. This allows nothing.
  [[nodiscard]] std::expected<void, Refusal> CountsButForItsKey(const Encoding::Approval& _approval) const noexcept;
  [[nodiscard]] std::expected<void, Refusal> CountsButForItsKey(const Encoding::HostingDecision& _decision) const noexcept;
  /// The approval by which a node may host an object of a task now: of several, the one that lasts longest, and one that
  /// marks the task not sensitive before any other. NotApproved when there is none.
  [[nodiscard]] std::expected<Crypto::Hash256, Refusal> FindHostingApproval(const Crypto::Hash256& _task, const Crypto::Hash256& _object,
                                                                            const Crypto::Hash256& _node) const noexcept;
  /// Whether a task is sensitive, and every object of it. A task is, unless an approval that counts now says otherwise,
  /// so what this device has not learned yet leaves it so.
  [[nodiscard]] std::expected<bool, Refusal> IsSensitive(const Crypto::Hash256& _task) const noexcept;
  /// Who acts by a delegation: the holder of the token it names, or the agent. None where neither is held.
  [[nodiscard]] std::optional<Encoding::Principal> HolderOf(const Encoding::Delegation& _delegation) const noexcept;
  /// Who a call or a write is written down as, which a device signed and which names this delegation. That is its holder,
  /// but an agent only on a device where it may work and if the delegation was given. Else it is the device: it could
  /// name anybody's delegation.
  [[nodiscard]] Encoding::Principal CallerOf(const std::optional<Encoding::Delegation>& _delegation,
                                             const Crypto::Hash256& _device) const noexcept;
  /// Whether what a device asks for in an agent's name is written down as the agent's: some delegation that was given lets
  /// the agent work there. Else the device only says so.
  [[nodiscard]] bool MayAskAsAgent(const Crypto::Hash256& _agent, const Crypto::Hash256& _device) const noexcept;
  /// Whether a delegation ever was one: signed by a device that decides or decided the task, for an agent of that task.
  /// One that has run out was, and so was one whose agent is stopped. Any device can sign another, a node too, and
  /// nothing that you are shown or that is decided about the agent may rest on it.
  [[nodiscard]] std::expected<void, Refusal> WasGiven(const Encoding::AgentDelegation& _delegation) const noexcept;
  /// The delegation by which an agent may work on a device now: of several, the one that lasts longest. It is NotHeld when
  /// there never was one for that device, and else says why the last one doesn't count. The agent's creation has to be
  /// here, since it alone says which task the agent is of.
  [[nodiscard]] std::expected<Crypto::Hash256, Refusal> FindAgentDelegation(const Crypto::Hash256& _agent,
                                                                            const Crypto::Hash256& _device) const noexcept;
  /// Whether an agent of a task may work on a device now. Of an agent of another task it says Invalid.
  [[nodiscard]] std::expected<void, Refusal> CheckAgentOf(const Crypto::Hash256& _agent, const Crypto::Hash256& _task,
                                                          const Crypto::Hash256& _device) const noexcept;
  /// Whether a delegation that nobody holds yet would count now, on any of the devices it names.
  [[nodiscard]] std::expected<void, Refusal> CheckAgentDelegation(const Encoding::AgentDelegation& _delegation) const noexcept;
  /// What a delegation lets its agent do with an object: nothing with one of another task or of none, with a task's own
  /// object, an agent or an audit log, and no writing of an app. The creation is missing where that can't be said yet.
  [[nodiscard]] std::expected<std::uint32_t, Refusal> AgentRightsOver(const Encoding::AgentDelegation& _delegation,
                                                                      const Crypto::Hash256& _object) const noexcept;

  /// Whether a token was ever given with authority, whatever became of it.
  [[nodiscard]] std::expected<void, Refusal> WasGiven(const Encoding::Token& _token) const noexcept;

  /// Whether what a device signs now under a certificate is taken: it is yours, not removed and not suspended, and the
  /// certificate is its own, is in force and is of accepted algorithms.
  [[nodiscard]] std::expected<void, Refusal> CheckSigner(const Encoding::SigningDevice& _signer) const noexcept;

  /// Whether the device decides an object that one device decides or writes, or the object is of neither kind.
  [[nodiscard]] bool MayDecide(const Encoding::CreateObject& _creation, const Crypto::Hash256& _device) const noexcept;

  /// The devices that decide an object one after another, as the log stands: the one its creation names and each heir
  /// after it, with the number of its chain up to which its writes count. Empty where the creation is not held or the
  /// object is of another kind.
  [[nodiscard]] std::vector<LineMember> LineOf(const Crypto::Hash256& _object) const noexcept;

  /// Whether the order of an object is judged write by write: one device decides or writes it, and that device has an
  /// heir (ADR-077). Of any other object each change is judged by itself.
  [[nodiscard]] bool IsInherited(const Encoding::CreateObject& _creation) const noexcept;

  /// Where the order of an inherited object ends as it is held: its last write in order, or the object's own name
  /// where none is. The creation is missing where the writes have to be read first (Orders::TakeMissing says which),
  /// and it is not held where there are more than are judged.
  [[nodiscard]] std::expected<Crypto::Hash256, Refusal> OrderHeadOf(const Crypto::Hash256& _object,
                                                                    const Encoding::CreateObject& _creation) const noexcept;

  /// Whether a change counts, as every device that holds the same log, the same chains and, of an inherited object,
  /// the same writes will say.
  [[nodiscard]] std::expected<Encoding::ChangeVerdict, Refusal> JudgeChange(std::span<const std::uint8_t> _change) const noexcept;

  /// Whether an item that is no change counts as its signer's: the record of an epoch, or a grant of its key. It is on
  /// the signer's chain at its place, a working key of the signer signed that far, and the signer was a device of yours
  /// at the position the item cites. Judged alike on every device that holds the same log and chains.
  [[nodiscard]] Encoding::ChangeVerdict JudgeChainItem(const Encoding::SigningDevice& _signer, const Encoding::ChainPlace& _place,
                                                       std::span<const Crypto::Hash256> _position,
                                                       const Encoding::LinkedItem& _item) const noexcept;

private:
  /// By what a delegation is judged: the clock, the clock without asking whether the root key that approved it is still in
  /// force, or no more than the log as it stood.
  enum class Basis : std::uint8_t
  {
    Now,
    NowByAnyRootKey,
    LogAlone
  };

  [[nodiscard]] std::expected<void, Refusal> CheckToken(const Encoding::Token& _token, Basis _basis) const noexcept;
  [[nodiscard]] std::expected<void, Refusal> CheckHosting(const Crypto::Hash256& _decision, Basis _basis) const noexcept;
  [[nodiscard]] std::expected<void, Refusal> JudgeHosting(const Encoding::HostingDecision& _decision, Basis _basis) const noexcept;
  /// Whether a decision for a node rests on an approval that allows it now, and one for another device on none.
  [[nodiscard]] std::expected<void, Refusal> CheckWhatItRestsOn(const Encoding::HostingDecision& _decision, Basis _basis) const noexcept;
  [[nodiscard]] std::expected<void, Refusal> JudgeApproval(const Encoding::Approval& _approval, Basis _basis) const noexcept;
  /// The delegation of a principal that acts on a device: its token, and for an active object the device's hosting decision.
  [[nodiscard]] std::expected<const Encoding::Token*, Refusal> CheckDelegation(const Encoding::Principal& _holder,
                                                                               const Crypto::Hash256& _device,
                                                                               const Encoding::Delegation& _delegation,
                                                                               Basis _basis) const noexcept;
  /// A delegation to an agent, for one that acts on a device.
  [[nodiscard]] std::expected<void, Refusal> JudgeAgentDelegation(const Encoding::AgentDelegation& _delegation,
                                                                  Basis _basis) const noexcept;
  /// That the agent is one of the task its delegation names, as far as this device can tell. A node is not sent the
  /// agent's creation, so where the store has none this says nothing against it.
  [[nodiscard]] std::expected<void, Refusal> CheckAgentsTask(const Encoding::AgentDelegation& _delegation) const noexcept;
  [[nodiscard]] bool MayRunAgent(const Encoding::AgentDelegation& _delegation, const Crypto::Hash256& _device) const noexcept;
  /// Whether whoever acts by a delegation may write the object, as every device will say of a change that cites it.
  [[nodiscard]] std::expected<Encoding::ChangeVerdict, Refusal> JudgeDelegatedWrite(const Encoding::Delegation& _delegation,
                                                                                    const Crypto::Hash256& _device,
                                                                                    const Crypto::Hash256& _object) const noexcept;
  /// Whether a device decides, now or at any time, for whoever decided first.
  [[nodiscard]] bool Decides(const Crypto::Hash256& _firstDecider, const Crypto::Hash256& _device, Basis _basis) const noexcept;
  /// What a token and a hosting decision have in common: who signed, where the log stood, and from when until when.
  [[nodiscard]] std::expected<void, Refusal> CheckIssued(const Encoding::SigningDevice& _signer, std::span<const Crypto::Hash256> _position,
                                                         std::uint64_t _issuedAtNanoseconds, std::uint64_t _expiresAtNanoseconds,
                                                         Basis _basis) const noexcept;
  /// These rights over an object for somebody who may not publish: without the right to write where the object is an app
  /// or is not on this device. The creation is missing where that can't be said yet.
  [[nodiscard]] std::expected<std::uint32_t, Refusal> WithoutPublishing(const Crypto::Hash256& _object,
                                                                        std::uint32_t _rights) const noexcept;
  /// Whether a device may publish an app: a home device that you use yourself. What an app consists of runs on every
  /// machine of yours, so publishing is for you to do, and not for a node, a cache or a server (ADR-096). It goes by how
  /// the log added the device, which every device reads alike.
  [[nodiscard]] bool MayPublish(const Crypto::Hash256& _device) const noexcept;
  /// Whether a device is in the line that decides, at any time, for whoever decided first.
  [[nodiscard]] bool IsInDecidingLine(const Crypto::Hash256& _firstDecider, const Crypto::Hash256& _device) const noexcept;

  /// How the rules admit an item that is held at `_link` of its signer's chain. Where the working key it names is not
  /// known, or did not sign that far, it is held or refused if it would be so under any working key, and else undecided.
  [[nodiscard]] Rules::Admission AdmissionOf(const Encoding::SigningDevice& _signer, const Rules::ChainLink& _link,
                                             std::span<const Crypto::Hash256> _position) const noexcept;

  /// The order of an inherited object, judged over the writes that are held. None where they have to be read first.
  [[nodiscard]] HeldOrder* JudgedOrderOf(const Crypto::Hash256& _object, const Crypto::Hash256& _firstDecider) const noexcept;

  const KeyLog& m_log;
  const CredentialBook& m_credentials;
  Creations& m_creations;
  const ChainBook& m_chains;
  const TrustedClock& m_clock;
  Orders& m_orders;
};

/// The one device that decides an object or writes it, or none for a merge object.
[[nodiscard]] const Crypto::Hash256* DeciderOf(const Encoding::CreateObject& _creation) noexcept;

} // namespace Neuron::BrokerCore
