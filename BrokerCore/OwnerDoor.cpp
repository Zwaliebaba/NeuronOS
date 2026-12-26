// BrokerCore/OwnerDoor.cpp
#include "pch.h"
#include "BrokerCore/OwnerDoor.h"
#include "Encoding/KeptCalls.h"

#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::OwnerAnswer;
using PCode::Outcome;

/// A kept value and what a call's answer has around it.
constexpr std::uint32_t BOX_ANSWER_BYTES_MAX = static_cast<std::uint32_t>(Encoding::OWNER_BOX_BYTES_MAX) + 4096;

} // namespace

void ReadKept(Neighbor& _store, const Crypto::Hash256& _name,
              std::function<void(std::optional<std::vector<std::uint8_t>>&&)>&& _onRead) noexcept
{
  ReadKeptOrSilence(_store, _name, [onRead = std::move(_onRead)](bool /*_hasStoreSaid*/, std::optional<std::vector<std::uint8_t>>&& _bytes)
                    { onRead(std::move(_bytes)); });
}

void ReadKeptOrSilence(Neighbor& _store, const Crypto::Hash256& _name,
                       std::function<void(bool, std::optional<std::vector<std::uint8_t>>&&)>&& _onRead) noexcept
{
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadKeptValue{_name}});
  if (!record)
  {
    _onRead(false, std::nullopt);
    return;
  }
  _store.Call(std::move(*record), BOX_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
              [onRead = std::move(_onRead)](CallResult&& _result)
              {
                const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                auto answer = bytes != nullptr ? Encoding::ReadBrokerToStoreAnswer(*bytes)
                                               : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                   std::unexpected(Encoding::EncodingFault::Truncated));
                auto* read = answer && answer->outcome == Outcome::Done && answer->results
                               ? std::get_if<Encoding::KeptValueRead>(&*answer->results)
                               : nullptr;
                onRead(read != nullptr, read != nullptr ? std::move(read->bytes) : std::nullopt);
              });
}

OwnerDoor::OwnerDoor(ServingParts& _parts) noexcept
  : m_parts(_parts),
    m_identity(_parts)
{
}

void OwnerDoor::SetTasksDesk(Desk&& _desk) noexcept
{
  m_tasks = std::move(_desk);
}

void OwnerDoor::SetBackupDesk(Desk&& _desk) noexcept
{
  m_backup = std::move(_desk);
}

void OwnerDoor::SetOutsideDesk(Desk&& _desk) noexcept
{
  m_outside = std::move(_desk);
}

void OwnerDoor::SetPairingDesk(Desk&& _desk) noexcept
{
  m_pairing = std::move(_desk);
}

void OwnerDoor::SetRootKeysDesk(Desk&& _desk) noexcept
{
  m_rootKeys = std::move(_desk);
}

void OwnerDoor::Ask(std::span<const std::uint8_t> _request, std::uint64_t _deadlineNanoseconds, OnAnswer&& _onAnswer) noexcept
{
  const auto request = Encoding::ReadOwnerRequest(_request);
  if (!request)
  {
    const bool isOfALaterBuild = request.error() == Encoding::EncodingFault::UnsupportedVersion;
    _onAnswer({.outcome = isOfALaterBuild ? Outcome::UnsupportedVersion : Outcome::Rejected,
               .detail = isOfALaterBuild ? 0 : DetailOf(PCode::Detail::BadValue),
               .body = {}});
    return;
  }
  switch (request->desk)
  {
  case Encoding::OwnerDesk::Identity:
    m_identity.Serve(request->body, _deadlineNanoseconds, std::move(_onAnswer));
    return;
  case Encoding::OwnerDesk::Tasks:
    if (m_tasks)
    {
      m_tasks(request->body, _deadlineNanoseconds, std::move(_onAnswer));
      return;
    }
    break;
  case Encoding::OwnerDesk::Pairing:
    if (m_pairing)
    {
      m_pairing(request->body, _deadlineNanoseconds, std::move(_onAnswer));
      return;
    }
    break;
  case Encoding::OwnerDesk::Backup:
    if (m_backup)
    {
      m_backup(request->body, _deadlineNanoseconds, std::move(_onAnswer));
      return;
    }
    break;
  case Encoding::OwnerDesk::Outside:
    if (m_outside)
    {
      m_outside(request->body, _deadlineNanoseconds, std::move(_onAnswer));
      return;
    }
    break;
  case Encoding::OwnerDesk::RootKeys:
    if (m_rootKeys)
    {
      m_rootKeys(request->body, _deadlineNanoseconds, std::move(_onAnswer));
      return;
    }
    break;
  case Encoding::OwnerDesk::Reserved3:
  case Encoding::OwnerDesk::Reserved6:
  case Encoding::OwnerDesk::Lock: // which the broker itself serves, before the door (BrokerCore/Broker.h)
    break;
  }
  _onAnswer({.outcome = Outcome::Rejected, .detail = DetailOf(PCode::Detail::BadValue), .body = {}});
}

void OwnerDoor::TakeCarriedSwitch(Encoding::SignedRecord&& _event, std::function<void()>&& _onDone) noexcept
{
  m_identity.TakeCarriedSwitch(std::move(_event), std::move(_onDone));
}

void OwnerDoor::Serve(Ipc::IncomingCallId _call, const Encoding::OwnerAsks& _asked, std::uint64_t _deadlineNanoseconds) noexcept
{
  Ask(_asked.request, _deadlineNanoseconds,
      [this, _call](OwnerAnswer&& _answer)
      {
        // What the desk says travels inside an answer of its own. The call itself was served.
        auto bytes = Encoding::WriteOwnerAnswer(_answer);
        if (!bytes)
        {
          const bool hasNoEffect = PCode::EffectOf(_answer.outcome) == PCode::Effect::None;
          Answer(m_parts.runtime, _call,
                 Encoding::RuntimeToBrokerAnswer{.outcome = hasNoEffect ? Outcome::Rejected : Outcome::NeedsChecking,
                                                 .detail = DetailOf(PCode::Detail::ResultTooLarge),
                                                 .results = {}});
          return;
        }
        Answer(
          m_parts.runtime, _call,
          Encoding::RuntimeToBrokerAnswer{.outcome = Outcome::Done, .detail = 0, .results = Encoding::OwnerAnswered{std::move(*bytes)}});
      });
}

// ── The stand-in for the screen ──

void OwnerDoor::ReadInbox() noexcept
{
  if (!m_parts.identity.hasFixtureKeys)
  {
    return;
  }
  ReadKept(m_parts.store, Encoding::KEPT_OWNER_INBOX,
           [this](std::optional<std::vector<std::uint8_t>>&& _bytes)
           {
             auto inbox = _bytes ? Encoding::ReadOwnerInbox(*_bytes) : std::unexpected(Encoding::EncodingFault::Truncated);
             if (!inbox || inbox->requests.empty())
             {
               return;
             }
             ReadKept(m_parts.store, Encoding::KEPT_OWNER_OUTBOX,
                      [this, inbox = std::move(*inbox)](std::optional<std::vector<std::uint8_t>>&& _kept) mutable
                      {
                        if (_kept)
                        {
                          auto outbox = Encoding::ReadOwnerOutbox(*_kept);
                          if (!outbox)
                          {
                            return; // what was carried out is unknown, so nothing is, until the tool writes both anew
                          }
                          m_outbox = std::move(*outbox);
                        }
                        TakeInbox(std::move(inbox));
                      });
           });
}

void OwnerDoor::TakeInbox(Encoding::OwnerInbox&& _inbox) noexcept
{
  for (Encoding::NumberedRecord& request : _inbox.requests)
  {
    if (request.number > m_outbox.doneThrough)
    {
      m_waiting.push_back(std::move(request));
    }
  }
  CarryOutNext();
}

void OwnerDoor::CarryOutNext() noexcept
{
  if (m_waiting.empty())
  {
    return;
  }
  const Encoding::NumberedRecord request = std::move(m_waiting.front());
  m_waiting.pop_front();
  Ask(request.record, Ipc::NO_DEADLINE,
      [this, number = request.number](OwnerAnswer&& _answer)
      {
        auto bytes = Encoding::WriteOwnerAnswer(_answer);
        if (!bytes)
        {
          bytes =
            Encoding::WriteOwnerAnswer({.outcome = Outcome::NeedsChecking, .detail = DetailOf(PCode::Detail::ResultTooLarge), .body = {}});
        }
        Keep({.number = number, .record = std::move(bytes).value_or(std::vector<std::uint8_t>{})});
      });
}

void OwnerDoor::Keep(Encoding::NumberedRecord&& _answer) noexcept
{
  m_outbox.doneThrough = _answer.number;
  m_outbox.answers.push_back(std::move(_answer));
  // The latest answers that fit. An answer that does not fit by itself leaves its number without one.
  auto bytes = Encoding::WriteOwnerOutbox(m_outbox);
  while (!bytes && !m_outbox.answers.empty())
  {
    m_outbox.answers.erase(m_outbox.answers.begin());
    bytes = Encoding::WriteOwnerOutbox(m_outbox);
  }
  if (!bytes)
  {
    return;
  }
  // A crash before this is durable carries the request out again at the next start, which changes nothing: a request
  // may arrive twice.
  m_parts.committer.Commit(
    [bytes = std::make_shared<std::vector<std::uint8_t>>(std::move(*bytes))](const Encoding::ChainPlace&)
    {
      CommitPlan plan;
      plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                          .value = {.name = Encoding::KEPT_OWNER_OUTBOX, .bytes = std::move(*bytes)}});
      return std::optional(std::move(plan));
    },
    [this](CommitEnd&& _end)
    {
      if (PCode::EffectOf(_end.outcome) == PCode::Effect::Done)
      {
        CarryOutNext();
      }
    });
}

} // namespace Neuron::BrokerCore
