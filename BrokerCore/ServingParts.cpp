// BrokerCore/ServingParts.cpp
#include "pch.h"
#include "BrokerCore/ServingParts.h"
#include "BrokerCore/KeyRenewal.h"
#include "Encoding/KeyEventShelf.h"

#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

template <class Results>
void AnswerWith(
  Neighbor& _neighbor, Ipc::IncomingCallId _call, const Encoding::ServiceAnswer<Results>& _answer,
  std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> (*_write)(const Encoding::ServiceAnswer<Results>&) noexcept) noexcept
{
  auto record = _write(_answer);
  if (record && _neighbor.Answer(_call, std::move(*record)))
  {
    return;
  }
  const bool hasNoEffect = PCode::EffectOf(_answer.outcome) == PCode::Effect::None;
  record = _write({.outcome = hasNoEffect ? PCode::Outcome::Rejected : PCode::Outcome::NeedsChecking,
                   .detail = DetailOf(PCode::Detail::ResultTooLarge),
                   .results = std::nullopt});
  if (!record || !_neighbor.Answer(_call, std::move(*record)))
  {
    // Not even that has room. A call that is refused was never started, which would be untrue for one that was.
    if (hasNoEffect)
    {
      _neighbor.Refuse(_call);
    }
  }
}

} // namespace

std::uint32_t DetailOf(Refusal _refusal) noexcept
{
  switch (_refusal)
  {
  case Refusal::CreationMissing:
    return DetailOf(Encoding::ServiceDetail::NotHere);
  case Refusal::NotHeld:
    return DetailOf(Encoding::ServiceDetail::TooFarBehind);
  case Refusal::Invalid:
    return DetailOf(PCode::Detail::CapabilityInvalid);
  case Refusal::Expired:
    return DetailOf(PCode::Detail::CapabilityExpired);
  case Refusal::Revoked:
    return DetailOf(PCode::Detail::CapabilityRevoked);
  case Refusal::NotApproved:
    return DetailOf(Encoding::ServiceDetail::ApprovalNeeded);
  case Refusal::NotAHost:
    break;
  }
  return DetailOf(Encoding::ServiceDetail::NotAHost);
}

void Answer(Neighbor& _runtime, Ipc::IncomingCallId _call, const Encoding::RuntimeToBrokerAnswer& _answer) noexcept
{
  AnswerWith(_runtime, _call, _answer, &Encoding::WriteRuntimeToBrokerAnswer);
}

void Answer(Neighbor& _store, Ipc::IncomingCallId _call, const Encoding::StoreToBrokerAnswer& _answer) noexcept
{
  AnswerWith(_store, _call, _answer, &Encoding::WriteStoreToBrokerAnswer);
}

std::expected<void, Refusal> CheckEgress(const LocalIdentity& _identity, const Crypto::Hash256& _device,
                                         std::span<const Crypto::Hash256> _objects) noexcept
{
  const Encoding::AddDevice* device = _identity.log.FindDevice(_device);
  if (device == nullptr || !_identity.log.IsAccepted(_device))
  {
    return std::unexpected(Refusal::Revoked);
  }
  if (device->role != Encoding::DeviceRole::Node)
  {
    return {};
  }
  // All of them are looked at before anything is fetched, so that one round fetches for all.
  bool isMissing = false;
  for (const Crypto::Hash256& object : _objects)
  {
    const auto hosting = _identity.authority.FindHosting(object, _device);
    if (!hosting && hosting.error() != Refusal::CreationMissing)
    {
      return std::unexpected(hosting.error());
    }
    isMissing = isMissing || !hosting;
  }
  return isMissing ? std::expected<void, Refusal>(std::unexpected(Refusal::CreationMissing)) : std::expected<void, Refusal>{};
}

std::vector<Encoding::RecordVerdict> TakeCredentials(ServingParts& _parts, const Encoding::Credentials& _credentials) noexcept
{
  CredentialBook::Taken taken = _parts.identity.credentials.Take(_credentials);
  KeepCredentials(_parts, std::move(taken.added));
  return taken.verdicts;
}

void KeepCredentials(ServingParts& _parts, Encoding::Credentials&& _added) noexcept
{
  if (_added.items.empty())
  {
    return;
  }
  _parts.view.Bump();
  _parts.committer.Commit(
    [added = std::move(_added)](const Encoding::ChainPlace&) -> std::optional<CommitPlan>
    {
      auto record = Encoding::WriteCredentials(added);
      if (!record)
      {
        return std::nullopt;
      }
      CommitPlan plan;
      plan.entries.emplace_back(Encoding::CommitCredentials{std::move(*record)});
      return plan;
    },
    [](CommitEnd&&) {});
}

void StateHeirs(ServingParts& _parts) noexcept
{
  constexpr std::size_t STATED_ANSWER_BYTES_MAX = 64;
  const Rules::JudgedLog& judged = _parts.identity.log.Judged();
  Encoding::StateHeirs stated{.self = _parts.identity.Self(), .heirs = {}};
  for (const Rules::KeyEvent& event : judged.events)
  {
    const Rules::DeviceStanding standing = Rules::StandingOf(judged, event.id);
    const Rules::Heir heir = standing.isYours && standing.isRemoved ? Rules::HeirOf(judged, event.id) : Rules::Heir{};
    if (heir.isNamed && stated.heirs.size() < Encoding::SERVICE_LIST_MAX)
    {
      stated.heirs.push_back({.device = event.id, .heir = heir.device, .start = heir.start.number});
    }
  }
  if (stated == _parts.stated)
  {
    return;
  }
  _parts.stated = stated;
  auto record = Encoding::WriteBrokerToStore(stated);
  _parts.store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}), STATED_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
                    [](CallResult&&) {});
}

void OnKeyLogChanged(ServingParts& _parts) noexcept
{
  if (_parts.hasEnded)
  {
    return; // another log is read from the store by now, and what follows from this one is nobody's to state
  }
  LocalIdentity& identity = _parts.identity;
  identity.clock.TakeLowering(identity.log.Judged());
  _parts.sessions.KeepAddressesOf(identity.log.Members());
  _parts.sessions.SetPeers(identity.PeerDevices());
  _parts.view.Bump();
  identity.orders.Forget(); // who decides an object may be another device now
  StateHeirs(_parts);
  RenewWorkingKeyIfLifted(_parts);
}

namespace
{

/// A commit that has the store hold events which came back from the shelf: as many as one commit has entries and
/// room for. The rest is handed back to the log, and follows. Nothing when none came back.
[[nodiscard]] std::optional<CommitPlan> PlanReturnedEvents(ServingParts& _parts, KeyLog& _log) noexcept
{
  std::vector<Encoding::SignedRecord> returned = _log.TakeReturnedEvents();
  if (returned.empty())
  {
    return std::nullopt;
  }
  constexpr std::size_t RETURNED_BYTES_MAX = std::size_t{2} * 1024 * 1024;
  CommitPlan plan;
  std::size_t count = 0;
  std::size_t sizeBytes = 0;
  for (; count < returned.size() && (count + 1) * 2 <= Encoding::COMMIT_ENTRIES_MAX; ++count)
  {
    sizeBytes += returned[count].record.size() + returned[count].signatures.size();
    if (count != 0 && sizeBytes > RETURNED_BYTES_MAX)
    {
      break;
    }
    plan.entries.emplace_back(Encoding::CommitKeyEvent{returned[count].record});
    plan.entries.emplace_back(Encoding::CommitSignatures{returned[count].signatures});
  }
  _log.ReturnReturnedEvents(
    {std::make_move_iterator(returned.begin() + static_cast<std::ptrdiff_t>(count)), std::make_move_iterator(returned.end())});
  returned.resize(count);
  _parts.returningKeyEvents = std::move(returned);
  return plan;
}

} // namespace

void HoldReturnedKeyEvents(ServingParts& _parts, std::function<void(bool)>&& _then) noexcept
{
  KeyLog& log = _parts.identity.log;
  if (!log.HasReturnedEvents())
  {
    _then(true);
    return;
  }
  auto then = std::make_shared<std::function<void(bool)>>(std::move(_then));
  _parts.committer.Commit(
    [&_parts, &log, then](const Encoding::ChainPlace&)
    {
      auto plan = PlanReturnedEvents(_parts, log);
      if (!plan)
      {
        // A commit that waited before this one had the store hold them. The committer calls no end for a plan of
        // nothing, so it is said here.
        (*then)(true);
      }
      return plan;
    },
    [&_parts, &log, then](CommitEnd&& _end)
    {
      std::vector<Encoding::SignedRecord> returned = std::exchange(_parts.returningKeyEvents, {});
      if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
      {
        log.ReturnReturnedEvents(std::move(returned));
        (*then)(false);
        return;
      }
      HoldReturnedKeyEvents(_parts, std::move(*then));
    });
}

void DropSpentKeyEvents(ServingParts& _parts) noexcept
{
  constexpr std::size_t DROPPED_NAMES_MAX = 1024;
  KeyLog& log = _parts.identity.log;
  if (!log.HasSpentEvents() && !log.HasShelfWork())
  {
    return;
  }
  // The commit is built when its turn comes, so that it holds what is to be done then. One commit does one thing, in
  // this order (ADR-148): an event that came back from the shelf is held by the store before the shelf is written
  // without it, and a shelf is written before the store drops what it now holds. So an event that the shelf keeps is
  // at no moment in neither. A drop is built only when nothing of the shelf waits, whoever asked for it.
  _parts.committer.Commit(
    [&_parts, &log](const Encoding::ChainPlace&) -> std::optional<CommitPlan>
    {
      if (auto held = PlanReturnedEvents(_parts, log))
      {
        return held;
      }
      CommitPlan plan;
      if (std::vector<KeyLog::Shelf> shelves = log.TakeChangedShelves(); !shelves.empty())
      {
        // One shelf fills a kept value, so each has a commit of its own.
        log.ReturnChangedShelves(std::span(shelves).subspan(1));
        shelves.resize(1);
        const Crypto::Hash256 name = Encoding::KeptShelfName(shelves.front().rootKey);
        auto written = Encoding::WriteKeyEventShelf({.events = shelves.front().records, .marks = shelves.front().marks});
        if (written)
        {
          plan.entries.emplace_back(
            Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker, .value = {.name = name, .bytes = std::move(*written)}});
        }
        else
        {
          // It holds nothing, or the log kept more than a kept value holds, which it does not do.
          plan.entries.emplace_back(Encoding::ForgetKeptValue{name});
        }
        _parts.keepingShelves = std::move(shelves);
        return plan;
      }
      KeyLog::SpentEvents events = log.TakeSpentEvents(DROPPED_NAMES_MAX);
      if (events.after.empty() && events.names.empty())
      {
        return std::nullopt;
      }
      _parts.droppingKeyEvents = events;
      plan.entries.emplace_back(Encoding::DropKeyEvents{.after = std::move(events.after), .names = std::move(events.names)});
      return plan;
    },
    [&_parts, &log](CommitEnd&& _end)
    {
      KeyLog::SpentEvents events = std::exchange(_parts.droppingKeyEvents, {});
      std::vector<Encoding::SignedRecord> returned = std::exchange(_parts.returningKeyEvents, {});
      const std::vector<KeyLog::Shelf> shelves = std::exchange(_parts.keepingShelves, {});
      if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
      {
        log.ReturnSpentEvents(std::move(events));
        log.ReturnReturnedEvents(std::move(returned));
        log.ReturnChangedShelves(shelves);
        return;
      }
      // More than one commit holds: the rest follows.
      DropSpentKeyEvents(_parts);
    });
}

} // namespace Neuron::BrokerCore
