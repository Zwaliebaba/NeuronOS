// BrokerCore/OwnNews.cpp
#include "pch.h"
#include "BrokerCore/OwnNews.h"

#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/KeyEvent.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>
#include <expected>
#include <span>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

template <class Result> [[nodiscard]] std::optional<Result> ResultOf(CallResult&& _result) noexcept
{
  auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
  auto answer =
    bytes != nullptr
      ? Encoding::ReadBrokerToStoreAnswer(*bytes)
      : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
  auto* result = answer && answer->outcome == PCode::Outcome::Done && answer->results ? std::get_if<Result>(&*answer->results) : nullptr;
  return result != nullptr ? std::optional<Result>(std::move(*result)) : std::nullopt;
}

} // namespace

Encoding::Credentials TakeOwnSuspension(LocalIdentity& _identity, const Encoding::PeerSuspension& _told) noexcept
{
  // Read before any signature is checked, only to see whether it is about this device: nothing else is done with what
  // was read here, and the log reads it again after the signature held.
  const auto event = Encoding::ReadKeyEvent(_told.suspension.record);
  const auto* suspension = event ? std::get_if<Encoding::SuspendDevice>(&event->body) : nullptr;
  if (suspension == nullptr || suspension->device != _identity.Self())
  {
    return {};
  }
  // The certificate first: the suspension's signature is checked with the working key it names. It goes the way of
  // every credential, through the book, so that the store keeps what the log holds from now on (finding 30): the log
  // says "taken" for a certificate it holds whatever signature comes with it later, and a store that then kept one
  // with a bad signature would lose, at the next start, everything signed under it. What the log makes of either
  // record is its own to say, and shows in whether this device counts as suspended after.
  Encoding::Credentials certificate;
  certificate.items.push_back({.kind = Encoding::CredentialKind::WorkingKeyCertificate,
                               .item = _told.certificate.record,
                               .signatures = _told.certificate.signatures});
  CredentialBook::Taken taken = _identity.credentials.Take(certificate);
  // The suspension alone stays in memory: it is an item of its signer's chain, which only sync brings with its place.
  // Should the store be given it with a signature that is no good, the reader gives it up at the next start, and it
  // is about this device alone.
  static_cast<void>(_identity.log.TakeEvents(std::span<const Encoding::SignedRecord>(&_told.suspension, 1)));
  return std::move(taken.added);
}

void TakeOwnSuspension(ServingParts& _parts, const Encoding::PeerSuspension& _told) noexcept
{
  const std::uint64_t before = _parts.identity.log.Revision();
  KeepCredentials(_parts, TakeOwnSuspension(_parts.identity, _told));
  if (_parts.identity.log.Revision() != before)
  {
    OnKeyLogChanged(_parts); // the view, the sessions and the store's heirs follow the log (finding 31)
  }
}

OwnNews::OwnNews(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

void OwnNews::Turn(bool _wasUnlocked) noexcept
{
  const KeyLog& log = m_parts.identity.log;
  if (m_isBusy || (m_hasLooked && m_revision == log.Revision()))
  {
    return;
  }
  m_hasLooked = true;
  m_revision = log.Revision();
  const Crypto::Hash256& self = m_parts.identity.Self();
  std::vector<Crypto::Hash256> news = log.NewsOf(self);
  std::erase_if(news, [this](const Crypto::Hash256& _event) { return m_known.contains(_event); });
  if (news.empty())
  {
    return;
  }
  const bool isRemoved = Rules::StandingOf(log.Judged(), self).isRemoved;
  if (!_wasUnlocked)
  {
    m_known.insert(news.begin(), news.end());
    m_learned = Learned{.isRemoved = isRemoved, .locks = false};
    return;
  }
  m_isBusy = true;
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadKeptValue{Encoding::KEPT_NEWS_LOCKED_FOR}});
  m_parts.store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}),
                     static_cast<std::uint32_t>(Encoding::NEWS_LOCKED_FOR_BYTES_MAX + 4096), Ipc::NO_DEADLINE,
                     [this, news = std::move(news), isRemoved](CallResult&& _result) mutable
                     {
                       // A list that is not there, or does not read, names nothing.
                       const auto read = ResultOf<Encoding::KeptValueRead>(std::move(_result));
                       auto lockedFor = read && read->bytes ? Encoding::ReadNewsLockedFor(*read->bytes)
                                                            : std::expected<Encoding::NewsLockedFor, Encoding::EncodingFault>(
                                                                std::unexpected(Encoding::EncodingFault::Truncated));
                       Decide(std::move(news), isRemoved, lockedFor ? std::move(lockedFor->events) : std::vector<Crypto::Hash256>{});
                     });
}

void OwnNews::Decide(std::vector<Crypto::Hash256>&& _news, bool _isRemoved, std::vector<Crypto::Hash256>&& _lockedFor) noexcept
{
  m_known.insert(_news.begin(), _news.end());
  std::erase_if(_news, [&_lockedFor](const Crypto::Hash256& _event) { return std::ranges::find(_lockedFor, _event) != _lockedFor.end(); });
  if (_news.empty())
  {
    m_isBusy = false; // it has locked for all of it before, and was unlocked since
    return;
  }
  _lockedFor.insert(_lockedFor.end(), _news.begin(), _news.end());
  if (_lockedFor.size() > Encoding::NEWS_LOCKED_FOR_MAX)
  {
    _lockedFor.erase(_lockedFor.begin(), _lockedFor.end() - static_cast<std::ptrdiff_t>(Encoding::NEWS_LOCKED_FOR_MAX));
  }
  auto kept = Encoding::WriteNewsLockedFor({.events = std::move(_lockedFor)});
  const auto lock = [this, _isRemoved]
  {
    m_isBusy = false;
    m_learned = Learned{.isRemoved = _isRemoved, .locks = true};
  };
  if (!kept)
  {
    lock();
    return;
  }
  // Durable before the device locks: after a power cut it would lock again on the same news. However the commit ends,
  // the device locks.
  m_parts.committer.Commit(
    [kept = std::move(*kept)](const Encoding::ChainPlace&) mutable -> std::optional<CommitPlan>
    {
      CommitPlan plan;
      plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                          .value = {.name = Encoding::KEPT_NEWS_LOCKED_FOR, .bytes = std::move(kept)}});
      return plan;
    },
    [lock](CommitEnd&&) { lock(); });
}

std::optional<OwnNews::Learned> OwnNews::TakeLearned() noexcept
{
  return std::exchange(m_learned, std::nullopt);
}

} // namespace Neuron::BrokerCore
