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
#include <vector>

namespace Neuron::BrokerCore
{

/// What the book holds at most (AGENTS.md R16). An item beyond it is left with whoever offered it.
inline constexpr std::size_t CREDENTIALS_HELD_MAX = 16384;
inline constexpr std::size_t CREDENTIAL_BYTES_HELD_MAX = std::size_t{64} * 1024 * 1024;
/// Of that, what only a withdrawal may take. So whoever can fill the book can't keep you from ending what you approved.
inline constexpr std::size_t CREDENTIALS_FOR_WITHDRAWALS = 1024;
inline constexpr std::size_t CREDENTIAL_BYTES_FOR_WITHDRAWALS = std::size_t{8} * 1024 * 1024;

class CredentialBook
{
public:
  /// The log outlives the book.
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

  /// Whether a device of yours has ended an approval or a hosting decision. Any home or cache device may, whatever became
  /// of it since, because all it can do so is take away: that is what lets a withdrawal mean the same whenever it arrives.
  [[nodiscard]] bool IsWithdrawn(const Crypto::Hash256& _name) const noexcept;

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

private:
  [[nodiscard]] Encoding::RecordVerdict TakeOne(const Crypto::Hash256& _name, const Encoding::Credential& _item) noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeSigned(const Crypto::Hash256& _name, const Encoding::Credential& _item) noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeApproval(const Crypto::Hash256& _name, const Encoding::Credential& _item,
                                                     const Encoding::SignatureRecord& _signatures) noexcept;
  /// Whether the device that an item says signed it is the one these working keys are certified for.
  [[nodiscard]] Encoding::RecordVerdict JudgeSigner(const Encoding::SigningDevice& _signer,
                                                    const Encoding::KeyGroup& _workingKeys) const noexcept;
  [[nodiscard]] bool HasRoomFor(const Encoding::Credential& _item) const noexcept;

  KeyLog& m_log;
  std::map<Crypto::Hash256, Encoding::Credential> m_items; // as they came, to hand on
  std::map<Crypto::Hash256, Encoding::Token> m_tokens;
  std::map<Crypto::Hash256, Encoding::HostingDecision> m_hostingDecisions;
  std::map<Crypto::Hash256, Encoding::Approval> m_approvals;
  std::map<Crypto::Hash256, std::set<Crypto::Hash256>> m_withdrawn; // the devices that ended it, by the name of what they ended
  std::size_t m_bytes = 0;
};

} // namespace Neuron::BrokerCore
