// BrokerCore/CredentialBook.h
//
// The certificates, tokens and hosting decisions this device holds, each with the signatures over it (ADR-050). An item
// is in the book once a working key of one of your devices is known to have signed it. What it is worth now is for
// BrokerCore/Authority.h, which looks at the log and the clock.
//
// An item's signature is checked before the item is read: it names a group of working keys, and the certificate of
// each group is known first.
#pragma once

#include "BrokerCore/KeyLog.h"
#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Credentials.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/Token.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

/// What the book holds at most (AGENTS.md R16). An item beyond it is left with whoever offered it.
inline constexpr std::size_t CREDENTIALS_HELD_MAX = 16384;
inline constexpr std::size_t CREDENTIAL_BYTES_HELD_MAX = std::size_t{64} * 1024 * 1024;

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

  /// Everything a machine needs to check these: the certificate, and each delegation with what it was made from. Nothing
  /// when one of them is not here, or when they are more than one record holds.
  [[nodiscard]] std::optional<Encoding::Credentials> Collect(const Crypto::Hash256& _certificate,
                                                             const std::vector<Encoding::Delegation>& _delegations) const noexcept;

  /// The first time after `_nowNanoseconds` at which something in the book runs out, or none.
  [[nodiscard]] std::optional<std::uint64_t> NextExpiryNanoseconds(std::uint64_t _nowNanoseconds) const noexcept;

private:
  [[nodiscard]] Encoding::RecordVerdict TakeOne(const Crypto::Hash256& _name, const Encoding::Credential& _item) noexcept;

  KeyLog& m_log;
  std::map<Crypto::Hash256, Encoding::Credential> m_items; // as they came, to hand on
  std::map<Crypto::Hash256, Encoding::Token> m_tokens;
  std::map<Crypto::Hash256, Encoding::HostingDecision> m_hostingDecisions;
  std::size_t m_bytes = 0;
};

} // namespace Neuron::BrokerCore
