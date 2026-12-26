// BrokerCore/VersionJudging.cpp
#include "pch.h"
#include "BrokerCore/VersionJudging.h"

#include "Crypto/HashKind.h"
#include "Encoding/Change.h"
#include "Rules/DecidedOrder.h"
#include "Rules/Freshness.h"

#include <algorithm>
#include <expected>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{

namespace
{

/// A page of writes, as the store gives them to whoever reads an order (BrokerCore/CheckRunner.cpp).
constexpr std::uint32_t WRITES_ANSWER_BYTES_MAX =
  (std::uint32_t{1} << 20u) + static_cast<std::uint32_t>(Encoding::CHANGE_BYTES_MAX) + 65536;

} // namespace

std::optional<Crypto::Hash256> LastTurnOf(const Rules::JudgedLog& _log) noexcept
{
  const auto isSwitch = [&_log](std::size_t _index)
  { return _log.events[_index].kind == Rules::KeyEventKind::Switch && _log.standings[_index] == Rules::EventStanding::Counts; };
  std::optional<Crypto::Hash256> last;
  for (std::size_t index = 0; index != _log.events.size(); ++index)
  {
    if (!isSwitch(index))
    {
      continue;
    }
    bool isSeen = false;
    for (std::size_t other = 0; other != _log.events.size() && !isSeen; ++other)
    {
      isSeen = other != index && isSwitch(other) && Rules::HasSeen(_log, other, index);
    }
    // The events are ordered by name, so the first that nothing has seen is the one with the lowest.
    if (!isSeen && !last)
    {
      last = _log.events[index].id;
    }
  }
  return last;
}

VersionJudging::VersionJudging(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

void VersionJudging::Serve(Ipc::IncomingCallId _call, const Encoding::JudgeVersions& _question) noexcept
{
  const auto asked = std::make_shared<Asked>();
  asked->call = _call;
  asked->question = _question;
  // During a contest nobody can suspend anything, so nothing is said to be admitted (ADR-130).
  if (m_parts.identity.isReadOnly || m_parts.identity.log.Judged().isContested)
  {
    Say(*asked, Encoding::VersionsVerdict::NotYet);
    return;
  }
  ReadPage(asked);
}

void VersionJudging::ReadPage(const std::shared_ptr<Asked>& _asked) noexcept
{
  auto record = Encoding::WriteBrokerToStore(Encoding::ReadWrites{.object = _asked->question.object, .start = _asked->readCount});
  m_parts.store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}), WRITES_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
                     [this, _asked](CallResult&& _result)
                     {
                       const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                       if (bytes == nullptr)
                       {
                         return; // the store is gone, and with it whoever would be answered
                       }
                       auto answer = Encoding::ReadBrokerToStoreAnswer(*bytes);
                       auto* read = answer && answer->results ? std::get_if<Encoding::WritesRead>(&*answer->results) : nullptr;
                       // An object with more writes than an order is judged over is not judged here either.
                       if (read == nullptr || read->changes.empty() ||
                           _asked->readCount + read->changes.size() > Rules::ORDER_ENTRY_CEILING)
                       {
                         Say(*_asked, Encoding::VersionsVerdict::NotYet);
                         return;
                       }
                       JudgePage(_asked, std::make_shared<Encoding::WritesRead>(std::move(*read)));
                     });
}

void VersionJudging::JudgePage(const std::shared_ptr<Asked>& _asked, const std::shared_ptr<Encoding::WritesRead>& _page) noexcept
{
  m_parts.checks.Run(
    [this, _asked, _page](bool _isLast)
    {
      const Authority& authority = m_parts.identity.authority;
      const Crypto::Hash256& object = _asked->question.object;
      // What the page adds is put together first: the check may be made again from its start.
      // Each write with whether it is of the deciding line, and what it follows.
      struct Read
      {
        Crypto::Hash256 name{};
        std::vector<Crypto::Hash256> follows;
        bool isOfLine = false;
      };
      std::vector<Read> writes;
      std::set<Crypto::Hash256> signers;
      bool hasSeenVersion = _asked->hasSeenVersion;
      bool isOneNotAdmitted = false;
      bool isOneNotYet = false;
      std::vector<LineMember> line;
      for (const std::vector<std::uint8_t>& bytes : _page->changes)
      {
        const auto change = Encoding::ReadChange(bytes);
        const auto* write = change ? std::get_if<Encoding::WriteObject>(&change->body) : nullptr;
        if (write == nullptr || write->object != object)
        {
          Say(*_asked, Encoding::VersionsVerdict::NotYet); // not what was asked for
          return CheckStep::Done;
        }
        // Judging one has the creation fetched, which says who decides. Before the version asked about only the first
        // is judged, for that.
        const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, bytes);
        hasSeenVersion = hasSeenVersion || name == _asked->question.version;
        std::expected<Encoding::ChangeVerdict, Refusal> verdict = Encoding::ChangeVerdict::NotYet;
        if (line.empty() || hasSeenVersion)
        {
          verdict = authority.JudgeChange(bytes);
          if (!verdict && verdict.error() == Refusal::CreationMissing && !_isLast)
          {
            return CheckStep::NeedsCreations;
          }
        }
        if (line.empty())
        {
          line = authority.LineOf(object);
        }
        // A write of a device outside the deciding line is no part of the object's order, and keeps nothing (ADR-077).
        const bool isOfLine = std::ranges::contains(line, change->signer.device, &LineMember::device);
        writes.push_back({.name = name, .follows = write->follows, .isOfLine = isOfLine});
        if (!isOfLine)
        {
          continue;
        }
        if (!hasSeenVersion)
        {
          continue;
        }
        signers.insert(change->signer.device);
        isOneNotYet = isOneNotYet || !verdict || *verdict == Encoding::ChangeVerdict::NotYet;
        isOneNotAdmitted =
          isOneNotAdmitted || (verdict && (*verdict == Encoding::ChangeVerdict::Held || *verdict == Encoding::ChangeVerdict::Refused));
      }
      if (line.empty())
      {
        Say(*_asked, Encoding::VersionsVerdict::NotYet); // nobody is known to decide it
        return CheckStep::Done;
      }
      for (const Read& read : writes)
      {
        // What a passed-over write followed stands in its place, as far back as that goes.
        std::vector<Crypto::Hash256> follows;
        for (const Crypto::Hash256& followed : read.follows)
        {
          const auto passed = _asked->passedOver.find(followed);
          if (passed == _asked->passedOver.end())
          {
            follows.push_back(followed);
          }
          else
          {
            follows.insert(follows.end(), passed->second.begin(), passed->second.end());
          }
        }
        if (!read.isOfLine)
        {
          if (_asked->passedOver.size() < ORDER_PASSED_OVER_MAX && follows.size() <= Encoding::FOLLOWED_CHANGES_MAX)
          {
            _asked->passedOver.emplace(read.name, std::move(follows));
          }
          continue;
        }
        for (const Crypto::Hash256& followed : follows)
        {
          _asked->unfollowed.erase(followed);
        }
        _asked->unfollowed.insert(read.name);
      }
      _asked->signers.merge(signers);
      _asked->hasSeenVersion = hasSeenVersion;
      _asked->isOneNotAdmitted = _asked->isOneNotAdmitted || isOneNotAdmitted;
      _asked->isOneNotYet = _asked->isOneNotYet || isOneNotYet;
      _asked->readCount += _page->changes.size();
      if (_page->isLast)
      {
        Finish(*_asked);
      }
      else
      {
        ReadPage(_asked);
      }
      return CheckStep::Done;
    });
}

void VersionJudging::Finish(const Asked& _asked) noexcept
{
  using Encoding::VersionsVerdict;
  // One head, by the writes of those who decide. Two are two values, and none is a store that holds a circle.
  if (_asked.unfollowed.size() != 1)
  {
    Say(_asked, _asked.unfollowed.empty() ? VersionsVerdict::NotYet : VersionsVerdict::NotAdmitted);
    return;
  }
  const Crypto::Hash256& value = *_asked.unfollowed.begin();
  if (_asked.isOneNotAdmitted)
  {
    Say(_asked, VersionsVerdict::NotAdmitted, value);
    return;
  }
  // The store asked about another head than there is now, or about a version that is not among the writes: it asks again.
  const bool isAsSeen = _asked.hasSeenVersion && value == _asked.question.head;
  const bool isSettled = isAsSeen && !_asked.isOneNotYet && !m_parts.identity.log.Judged().isContested && IsViewFreshFor(_asked.signers);
  Say(_asked, isSettled ? VersionsVerdict::Admitted : VersionsVerdict::NotYet, value);
}

bool VersionJudging::IsViewFreshFor(const std::set<Crypto::Hash256>& _signers) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Rules::JudgedLog& log = identity.log.Judged();
  if (identity.isReadOnly)
  {
    return false;
  }
  const std::size_t memberCount = Rules::MemberCount(log);
  if (memberCount <= 1)
  {
    return true; // there is nobody to be behind
  }
  // Not yet reviewed by the owner (ADR-130): with two devices the other one counts although it signed, as it does for
  // a call (Rules::IsViewFresh). The strict answer is to leave this out.
  const bool doesSignerCount = memberCount <= 2;
  const std::uint64_t nowSeconds = identity.clock.NowNanoseconds() / NANOSECONDS_PER_SECOND;
  const std::uint64_t periodSeconds = FRESHNESS_NANOSECONDS / NANOSECONDS_PER_SECOND;
  const std::vector<Rules::LogSync> readings = identity.syncs.InSeconds();
  return std::ranges::any_of(readings,
                             [&](const Rules::LogSync& _sync)
                             {
                               if (_sync.device == identity.Self() || (_signers.contains(_sync.device) && !doesSignerCount))
                               {
                                 return false;
                               }
                               const Rules::DeviceStanding witness = Rules::StandingOf(log, _sync.device);
                               return witness.isYours && !witness.isRemoved && !witness.isSuspended && _sync.atSeconds <= nowSeconds &&
                                      nowSeconds - _sync.atSeconds <= periodSeconds;
                             });
}

void VersionJudging::Say(const Asked& _asked, Encoding::VersionsVerdict _verdict, const std::optional<Crypto::Hash256>& _value) noexcept
{
  Answer(m_parts.store, _asked.call,
         Encoding::StoreToBrokerAnswer{.outcome = PCode::Outcome::Done,
                                       .detail = 0,
                                       .results = Encoding::VersionsJudged{.verdict = _verdict,
                                                                           .view = m_parts.identity.orders.Pass(),
                                                                           .value = _value,
                                                                           .identityTurn = LastTurnOf(m_parts.identity.log.Judged())}});
}

} // namespace Neuron::BrokerCore
