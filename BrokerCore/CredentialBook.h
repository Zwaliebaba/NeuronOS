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
#include "BrokerCore/TrustedClock.h"
#include "Crypto/Hash256.h"
#include "Encoding/Approval.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Credentials.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/Keys.h"
#include "Encoding/SigningChain.h"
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

/// What the book holds at most of what one device signed: tokens, hosting decisions and approvals (AGENTS.md R16). Every
/// device has its own room, so one that was taken over can't fill another's. What finds no room is set aside.
inline constexpr std::size_t CREDENTIALS_HELD_MAX = 16384;
inline constexpr std::size_t CREDENTIAL_BYTES_HELD_MAX = std::size_t{16} * 1024 * 1024;
/// Beside that, what each device's withdrawals may take. Of a device's withdrawals about one matter only the latest is held.
inline constexpr std::size_t WITHDRAWALS_PER_DEVICE_MAX = 4096;
inline constexpr std::size_t WITHDRAWAL_BYTES_PER_DEVICE_MAX = std::size_t{2} * 1024 * 1024;
/// How many of a device's withdrawals are ever taken, with those that a later one replaced. The object store keeps each,
/// so this is what bounds it there.
inline constexpr std::size_t WITHDRAWALS_TAKEN_PER_DEVICE_MAX = 16384;
/// How long after a withdrawal something may be dated that was given before it. No clock may be further ahead of
/// another than this (TrustedClock::IsTooFarAhead).
inline constexpr std::uint64_t WITHDRAWAL_DOUBT_NANOSECONDS = FRESHNESS_NANOSECONDS;

/// A matter as a map finds it: the task and zeros, which name nothing, or the object and its host.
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
    std::size_t withdrawalsTakenPerDeviceMax = WITHDRAWALS_TAKEN_PER_DEVICE_MAX;
  };

  /// Both outlive the book. The clock may be made after it.
  CredentialBook(KeyLog& _log, const TrustedClock& _clock) noexcept;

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

  /// Whether a device of yours has ended an approval or a hosting decision: one that is held, by its name, or one that is
  /// not. Any home or cache device may, whatever became of it since, because all it can do so is take away: that is what
  /// lets a withdrawal mean the same whenever it arrives. A renewal ends with the decision it goes back to.
  [[nodiscard]] bool IsWithdrawn(const Crypto::Hash256& _name) const noexcept;
  [[nodiscard]] bool IsEnded(const Encoding::Approval& _approval) const noexcept;
  [[nodiscard]] bool IsEnded(const Encoding::HostingDecision& _decision) const noexcept;

  /// What something about these matters has to name so that nothing this device has heard of ends it. None when it is more
  /// than one record names.
  [[nodiscard]] std::optional<Encoding::GivenAfter> WhatIsKnownToEnd(std::span<const Encoding::WithdrawnMatter> _matters) const noexcept;
  /// When a matter was last withdrawn, by the clock of the device that did. None when it never was.
  [[nodiscard]] std::optional<std::uint64_t> LastWithdrawnNanoseconds(const Encoding::WithdrawnMatter& _matter) const noexcept;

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
  struct Withdrawal
  {
    std::uint64_t issuedAtNanoseconds = 0;
    Crypto::Hash256 name{};
    std::size_t bytes = 0;
  };
  struct Room
  {
    std::size_t count = 0;
    std::size_t bytes = 0;
    std::size_t takenCount = 0; // with those that are held no more
  };

  /// Whether an item is to be held as that device's: who signed it is right, and it finds room, which it then takes.
  [[nodiscard]] Encoding::RecordVerdict Admit(const Encoding::SigningDevice& _signer, const Encoding::KeyGroup& _workingKeys,
                                              const Encoding::Credential& _item) noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeWithdrawal(const Crypto::Hash256& _name, const Encoding::Credential& _item,
                                                       const Encoding::KeyGroup& _workingKeys) noexcept;
  [[nodiscard]] bool IsEnded(const MatterKey& _matter, std::uint64_t _issuedAtNanoseconds,
                             const Encoding::GivenAfter& _after) const noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeOne(const Crypto::Hash256& _name, const Encoding::Credential& _item) noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeSigned(const Crypto::Hash256& _name, const Encoding::Credential& _item) noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeApproval(const Crypto::Hash256& _name, const Encoding::Credential& _item,
                                                     const Encoding::SignatureRecord& _signatures) noexcept;
  /// Whether the device that an item says signed it is the one these working keys are certified for.
  [[nodiscard]] Encoding::RecordVerdict JudgeSigner(const Encoding::SigningDevice& _signer,
                                                    const Encoding::KeyGroup& _workingKeys) const noexcept;

  KeyLog& m_log;
  const TrustedClock& m_clock;
  Limits m_limits;
  std::map<Crypto::Hash256, Encoding::Credential> m_items; // as they came, to hand on
  std::map<Crypto::Hash256, Encoding::Token> m_tokens;
  std::map<Crypto::Hash256, Encoding::HostingDecision> m_hostingDecisions;
  std::map<Crypto::Hash256, Encoding::Approval> m_approvals;
  std::map<MatterKey, std::map<Crypto::Hash256, Withdrawal>> m_withdrawals; // the latest of each device
  std::set<Crypto::Hash256> m_withdrawalNames;                              // of every one that was taken
  std::map<Crypto::Hash256, Room> m_roomTaken;                              // by the withdrawals of a device
  std::map<Crypto::Hash256, Room> m_itemRoomTaken;                          // by what else a device signed
};

} // namespace Neuron::BrokerCore
