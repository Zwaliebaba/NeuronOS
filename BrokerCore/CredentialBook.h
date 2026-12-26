// BrokerCore/CredentialBook.h
//
// The certificates, tokens and hosting decisions this device holds, with the approvals some of these rest on and what
// ends them, each with the signatures over it (ADR-050, ADR-086). An item is in the book once a working key of one of
// your devices is known to have signed it, and an approval once the root key it names has signed it too. What it is
// worth now is for BrokerCore/Authority.h, which looks at the log and the clock.
//
// An item's signature is checked before the item is read: it names a group of working keys, and the certificate of
// each group is known first.
#pragma once

#include "BrokerCore/KeyLog.h"
#include "Crypto/Hash256.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/Approval.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Credentials.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/Keys.h"
#include "Encoding/SigningChain.h"
#include "Encoding/TaskRegions.h"
#include "Encoding/Token.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::BrokerCore
{

/// What the book holds at most of what one device signed: tokens, hosting decisions, approvals and limits to regions
/// (AGENTS.md R16). Every device has its own room, so one that was taken over can't fill another's. What finds no room is
/// set aside.
inline constexpr std::size_t CREDENTIALS_HELD_MAX = 16384;
inline constexpr std::size_t CREDENTIAL_BYTES_HELD_MAX = std::size_t{16} * 1024 * 1024;
/// Beside that, what each device's withdrawals may take, with those that a later one replaced: the object store keeps
/// every one that was taken. Every device has its own room, so no other one can fill it and keep you from ending what you
/// approved. A withdrawal is taken while its device's room is below both; once it is at one of them the room is full, and
/// a device whose room is full ends everything (CredentialBook::IsEnded).
inline constexpr std::size_t WITHDRAWALS_PER_DEVICE_MAX = 16384;
inline constexpr std::size_t WITHDRAWAL_BYTES_PER_DEVICE_MAX = std::size_t{8} * 1024 * 1024;

/// A matter as a map finds it: the task and zeros, which name nothing, the object and its host, or the agent and a one with
/// zeros, which name nothing either.
using MatterKey = std::pair<Crypto::Hash256, Crypto::Hash256>;
[[nodiscard]] MatterKey KeyOf(const Encoding::WithdrawnMatter& _matter) noexcept;

class CredentialBook
{
public:
  /// What a book holds at most. A test takes less, since to fill one for real takes minutes.
  struct Limits
  {
    std::size_t itemsMax = CREDENTIALS_HELD_MAX;
    std::size_t withdrawalsPerDeviceMax = WITHDRAWALS_PER_DEVICE_MAX;
  };

  /// The log outlives the book. The book has no clock: nothing it says depends on a time.
  explicit CredentialBook(KeyLog& _log) noexcept;

  struct Taken
  {
    std::vector<Encoding::RecordVerdict> verdicts; // one for each item, in their order
    Encoding::Credentials added;                   // those that were not in the book yet
  };
  /// Takes what holds. The items may cite each other in any order.
  [[nodiscard]] Taken Take(const Encoding::Credentials& _credentials) noexcept;

  [[nodiscard]] const Encoding::Token* FindToken(const Crypto::Hash256& _name) const noexcept;
  [[nodiscard]] const Encoding::HostingDecision* FindHostingDecision(const Crypto::Hash256& _name) const noexcept;
  [[nodiscard]] const std::map<Crypto::Hash256, Encoding::Token>& Tokens() const noexcept;
  [[nodiscard]] const std::map<Crypto::Hash256, Encoding::HostingDecision>& HostingDecisions() const noexcept;
  [[nodiscard]] const Encoding::Approval* FindApproval(const Crypto::Hash256& _name) const noexcept;
  [[nodiscard]] const std::map<Crypto::Hash256, Encoding::Approval>& Approvals() const noexcept;
  /// Every record that limits a task to regions, by its name, or none. What they come to is for BrokerCore/RegionLimits.h.
  [[nodiscard]] const std::map<Crypto::Hash256, Encoding::TaskRegions>* FindTaskRegions(const Crypto::Hash256& _task) const noexcept;

  [[nodiscard]] const Encoding::AgentDelegation* FindAgentDelegation(const Crypto::Hash256& _name) const noexcept;
  [[nodiscard]] const std::map<Crypto::Hash256, Encoding::AgentDelegation>& AgentDelegations() const noexcept;

  /// Whether a device of yours has stopped an agent. That is for good: unlike what IsEnded says of an approval, nothing
  /// that is given later counts again by naming the withdrawal (ADR-090).
  [[nodiscard]] bool IsAgentStopped(const Crypto::Hash256& _agent) const noexcept;

  /// Whether a device of yours has ended an approval or a hosting decision: one that is held, by its name, or one that is
  /// not. Something given is ended unless its list `after` names every withdrawal about its matter that is held and that
  /// no other replaces, or a removal of the device that made it. Dates decide nothing, so the answer is the same in every
  /// order of arrival and whatever any clock said. Any home or cache device may withdraw, whatever became of it since,
  /// because all it can do so is take away. A renewal ends with the decision it goes back to.
  ///
  /// A device whose room for withdrawals is full ends everything, about any matter, that does not name its removal: the
  /// book can't tell what the next one, which it will not hold, is about. Whether a room is full follows from what was
  /// taken, which the store keeps, so it is the same after a start and in every order of arrival.
  [[nodiscard]] bool IsWithdrawn(const Crypto::Hash256& _name) const noexcept;
  [[nodiscard]] bool IsEnded(const Encoding::Approval& _approval) const noexcept;
  [[nodiscard]] bool IsEnded(const Encoding::HostingDecision& _decision) const noexcept;
  /// The same for a delegation, which ends with its agent, and with a device whose room is full.
  [[nodiscard]] bool IsEnded(const Encoding::AgentDelegation& _delegation) const noexcept;

  /// What something about these matters has to name so that nothing this device has heard of ends it. None when it is more
  /// than one record names, or when nothing that is given now would count.
  [[nodiscard]] std::optional<Encoding::GivenAfter> WhatIsKnownToEnd(std::span<const Encoding::WithdrawnMatter> _matters) const noexcept;
  /// What a new withdrawal by a device about a matter replaces: those of its own that are held, as many as one may name.
  [[nodiscard]] std::vector<Crypto::Hash256> WhatReplaces(const Crypto::Hash256& _device,
                                                          const Encoding::WithdrawnMatter& _matter) const noexcept;

  /// Whether a device may end what was approved: a home or cache device that the log ever added.
  [[nodiscard]] bool MayWithdraw(const Crypto::Hash256& _device) const noexcept;

  /// Whether a root key gave this signature for an approval, and in a way that is enough. NotYet when the log does not
  /// name the key, or this build can't check it.
  [[nodiscard]] Encoding::RecordVerdict CheckRootSignature(const Crypto::Hash256& _approval,
                                                           const Encoding::GroupSignature& _signature) const noexcept;

  /// Everything a machine needs to check these: the certificate, and each delegation with what it was made from and
  /// the approval its hosting decisions rest on. Nothing when one of them is not here, or when they are more than one
  /// record holds.
  [[nodiscard]] std::optional<Encoding::Credentials> Collect(const Crypto::Hash256& _certificate,
                                                             const std::vector<Encoding::Delegation>& _delegations) const noexcept;

  /// The first time after `_nowNanoseconds` at which something in the book runs out, or none.
  [[nodiscard]] std::optional<std::uint64_t> NextExpiryNanoseconds(std::uint64_t _nowNanoseconds) const noexcept;

  /// What is held beyond a lower limit stays.
  void Limit(const Limits& _limits) noexcept;

  /// Whether there is room for one that this device signs and that is not a withdrawal. Those have a room of their own.
  [[nodiscard]] bool HasRoomFor(const Crypto::Hash256& _device, const Encoding::Credential& _item) const noexcept;

private:
  /// A device's withdrawals about one matter.
  struct Withdrawals
  {
    std::set<Crypto::Hash256> standing; // those that no other replaces
    std::set<Crypto::Hash256> replaced; // names, held or not: one of these that arrives late does not stand
  };
  /// What a device's withdrawals have taken, with those that stand no more.
  struct Room
  {
    std::size_t count = 0;
    std::size_t bytes = 0;
  };
  [[nodiscard]] bool IsFull(const Room& _room) const noexcept;

  /// Whether an item is to be held as that device's: who signed it is right, and it finds room, which it then takes.
  [[nodiscard]] Encoding::RecordVerdict Admit(const Encoding::SigningDevice& _signer, const Encoding::KeyGroup& _workingKeys,
                                              const Encoding::Credential& _item) noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeWithdrawal(const Crypto::Hash256& _name, const Encoding::Credential& _item,
                                                       const Encoding::KeyGroup& _workingKeys) noexcept;
  [[nodiscard]] bool IsEnded(const MatterKey& _matter, const Encoding::GivenAfter& _after) const noexcept;
  /// Whether what names these may be ended by a device at all: not a node, and none of its removals is named.
  [[nodiscard]] bool CanEnd(const Crypto::Hash256& _device, const Encoding::GivenAfter& _after) const noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeOne(const Crypto::Hash256& _name, const Encoding::Credential& _item) noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeSigned(const Crypto::Hash256& _name, const Encoding::Credential& _item) noexcept;
  /// The verdict on a withdrawal that is held and shown again: the signature shown has to hold as well.
  [[nodiscard]] Encoding::RecordVerdict CheckHeldWithdrawal(const Crypto::Hash256& _name, const Encoding::Credential& _item) const noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeApproval(const Crypto::Hash256& _name, const Encoding::Credential& _item,
                                                     const Encoding::SignatureRecord& _signatures) noexcept;
  /// Whether the device that an item says signed it is the one these working keys are certified for.
  [[nodiscard]] Encoding::RecordVerdict JudgeSigner(const Encoding::SigningDevice& _signer,
                                                    const Encoding::KeyGroup& _workingKeys) const noexcept;

  KeyLog& m_log;
  Limits m_limits;
  std::map<Crypto::Hash256, Encoding::Credential> m_items; // as they came, to hand on
  std::map<Crypto::Hash256, Encoding::Token> m_tokens;
  std::map<Crypto::Hash256, Encoding::HostingDecision> m_hostingDecisions;
  std::map<Crypto::Hash256, Encoding::Approval> m_approvals;
  std::map<Crypto::Hash256, Encoding::AgentDelegation> m_agentDelegations;
  std::map<Crypto::Hash256, std::map<Crypto::Hash256, Encoding::TaskRegions>> m_taskRegions; // by task and name
  std::map<MatterKey, std::map<Crypto::Hash256, Withdrawals>> m_withdrawals;                 // by matter and device
  std::set<Crypto::Hash256> m_withdrawalNames;                                               // of every one that was taken
  std::map<Crypto::Hash256, Room> m_roomTaken;                                               // by the withdrawals of a device
  std::map<Crypto::Hash256, Room> m_itemRoomTaken;                                           // by what else a device signed
};

} // namespace Neuron::BrokerCore
