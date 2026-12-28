// BrokerCore/VersionJudging.h
//
// Whether every version of an object from one of them up to its head is admitted (ADR-130). The object store asks
// before it counts the days of a version whose content may go, and again before it gives one up: it can't know itself,
// since it never hears of a suspension. A yes is said only on a view of your identity that is fresh by the word of a
// device that signed none of those versions, and that is not contested.
//
// The writes are read from the store page by page and judged as they come, so no more than a page of them is held.
#pragma once

#include "BrokerCore/Orders.h"
#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Ipc/CallEvent.h"
#include "Rules/KeyEventLog.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace Neuron::BrokerCore
{

/// A name for the judged log as it stands (ADR-130): the hash, as HashKind::IdentityTurn, of every event that cannot be
/// left out, by its name and its standing, in the order of the names, and then of whether the identity is contested.
/// Whatever the log takes that has an effect, and every standing that changes, gives another name; the order in which
/// the events arrived and a start give the same. A store compares it and never looks anything up by it.
[[nodiscard]] Crypto::Hash256 IdentityTurnOf(const Rules::JudgedLog& _log) noexcept;

class VersionJudging
{
public:
  /// The parts outlive this.
  explicit VersionJudging(ServingParts& _parts) noexcept;

  void Serve(Ipc::IncomingCallId _call, const Encoding::JudgeVersions& _question) noexcept;

private:
  /// One question while its writes are read.
  struct Asked
  {
    Ipc::IncomingCallId call{};
    Encoding::JudgeVersions question;
    std::uint64_t readCount = 0;
    /// The broker's view when the question came. Whatever it takes meanwhile, it then judged the pages by different
    /// logs, chains or certificates, and says nothing.
    std::uint64_t view = 0;
    /// The writes that count for the order and that no other of them follows, so far. Of an object that an heir
    /// decides the broker's order says what the value is, and this is not used.
    std::set<Crypto::Hash256> unfollowed;
    /// Writes of devices outside the line, and of a removed device above its heir's start, each with what it followed: a write of the line that was made to follow one
    /// of them counts as following that (BrokerCore/Orders.h). Beyond ORDER_PASSED_OVER_MAX they leave no trace, the
    /// object then seems to have two heads, and nothing is said to be admitted.
    std::map<Crypto::Hash256, std::vector<Crypto::Hash256>> passedOver;
    /// The devices that signed a version from the one asked about on.
    std::set<Crypto::Hash256> signers;
    bool hasSeenVersion = false;
    bool isRead = false; // every page was taken
    bool isOneNotAdmitted = false;
    bool isOneNotYet = false;
  };

  void ReadPage(const std::shared_ptr<Asked>& _asked) noexcept;
  void JudgePage(const std::shared_ptr<Asked>& _asked, const std::shared_ptr<Encoding::WritesRead>& _page) noexcept;
  /// Inside a check: whether it has to be made again once more is here.
  [[nodiscard]] CheckStep Finish(const Asked& _asked, bool _isLast) noexcept;
  void Say(const Asked& _asked, Encoding::VersionsVerdict _verdict, const std::optional<Crypto::Hash256>& _value = {}) noexcept;
  /// Whether this device's view is fresh for versions these devices signed: it has read, within the freshness period,
  /// the key events of a device of yours that is not this one and signed none of them.
  [[nodiscard]] bool IsViewFreshFor(const std::set<Crypto::Hash256>& _signers) const noexcept;

  ServingParts& m_parts;
};

} // namespace Neuron::BrokerCore
