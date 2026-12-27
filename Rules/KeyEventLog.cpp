// Rules/KeyEventLog.cpp
//
// Design/Identity.md, "Concurrent identity events", rules 1 to 7, and ADR-032 for what those rules leave open.
//
// The shape of it:
//
//   1. Authority comes from the past. Whether an event's signers had the authority to sign it is worked out from the
//      events it rests on and the events it names, and from nothing else (ADR-033), so it is worked out once, in an order
//      that puts every event after its past, by judging the past as a log of its own.
//   2. What is void is worked out for a set of events as a whole: for a past, and at the end for everything given.
//      A switch that stands voids first. Then a removal voids what it had not seen of the key or the device it
//      removes, and void spreads to what rests on a void event. What cannot be settled that way is a conflict.
//
//   3. An event waits only for what it rests on. What it merely says it had seen may be missing, and is then not
//      there. So what is void can be dropped without stranding what is not, and the judgment says what can be.
//
// Nothing here reads a clock, and no result depends on the order the events were given in: they are sorted by their
// hash before anything else is done.
#include "pch.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>

namespace Neuron::Rules
{

namespace
{

constexpr std::size_t WORD_BITS = 64;

using Mask = std::vector<std::uint64_t>;

[[nodiscard]] bool TestBit(const std::uint64_t* _words, std::size_t _index) noexcept
{
  return ((_words[_index / WORD_BITS] >> (_index % WORD_BITS)) & 1u) != 0;
}

void SetBit(std::uint64_t* _words, std::size_t _index) noexcept
{
  _words[_index / WORD_BITS] |= std::uint64_t{1} << (_index % WORD_BITS);
}

[[nodiscard]] const std::uint64_t* PastOf(const JudgedLog& _log, std::size_t _event) noexcept
{
  return _log.ancestors.data() + _event * _log.wordCount;
}

[[nodiscard]] bool RestsOnRootAuthority(KeyEventKind _kind) noexcept
{
  return _kind != KeyEventKind::Inception && _kind != KeyEventKind::Suspend;
}

// What judging needs beside the log itself.
struct Workings
{
  // Every judged event after its past. Ties are broken by id, since the events are sorted by it.
  std::vector<std::size_t> order;
  // 1 when the event's signers had the authority to sign it, according to its past.
  std::vector<std::uint8_t> isAuthorized;
  // The event the signer's authority came from: the one that made the key a root key, or that added the device.
  std::vector<std::size_t> source;
  // For each event, the events that void it if they count (rule 3, and the lower of two replacements of one key).
  std::vector<std::vector<std::size_t>> challengers;
  // Row e, as in JudgedLog::ancestors: what event e rests on, all the way down.
  std::vector<std::uint64_t> rests;
  // For a replacement of a root key: the event that made the key it removes a root key.
  std::vector<std::size_t> subjectSource;
  // For each event, the events it says it rests on.
  std::vector<std::vector<std::size_t>> restsOn;
  // 1 for a suspension beyond what its signer may have in force. It is not judged.
  std::vector<std::uint8_t> isSurplus;
};

// Whether `_event` rests on `_on`, directly or through what it rests on. That is what "after" means for a switch: an
// event that only names a switch could have been signed by anyone who had seen it (ADR-033).
[[nodiscard]] bool RestsOn(const JudgedLog& _log, const Workings& _workings, std::size_t _event, std::size_t _on) noexcept
{
  return TestBit(_workings.rests.data() + _event * _log.wordCount, _on);
}

struct RootState
{
  bool hasInception = false;
  std::array<Crypto::Hash256, 2> keys{};
  std::array<std::size_t, 2> keySources{NO_EVENT, NO_EVENT};
  Crypto::Hash256 fallbackCommitment{};
  // The event that committed to the fallback key: the inception, or the last switch that counts.
  std::size_t commitmentSource = NO_EVENT;
  // Every key that is or was a root key.
  std::vector<Crypto::Hash256> everKeys;
};

// A removal of a device that takes effect: it counts, or it is kept while the identity is contested.
[[nodiscard]] bool Removes(const JudgedLog& _log, const std::vector<EventStanding>& _standings, std::size_t _event) noexcept
{
  return _log.events[_event].kind == KeyEventKind::Remove &&
         (_standings[_event] == EventStanding::Counts || _standings[_event] == EventStanding::Kept);
}

[[nodiscard]] bool CountsAs(const JudgedLog& _log, const std::vector<EventStanding>& _standings, std::size_t _event,
                            KeyEventKind _kind) noexcept
{
  return _standings[_event] == EventStanding::Counts && _log.events[_event].kind == _kind;
}

// The root keys and the fallback commitment that the events that count leave. Two events that change the root keys
// and both count are never concurrent (ADR-032), so going through them in order is going through a line.
[[nodiscard]] RootState FoldRoots(const JudgedLog& _log, const Workings& _workings, const std::vector<EventStanding>& _standings) noexcept
{
  RootState state;
  for (const std::size_t index : _workings.order)
  {
    if (_standings[index] != EventStanding::Counts)
    {
      continue;
    }
    const KeyEvent& event = _log.events[index];
    if (event.kind == KeyEventKind::Inception || event.kind == KeyEventKind::Switch)
    {
      state.hasInception = true;
      state.keys = event.rootKeys;
      state.keySources = {index, index};
      state.fallbackCommitment = event.fallbackCommitment;
      state.commitmentSource = index;
      state.everKeys.push_back(event.rootKeys[0]);
      state.everKeys.push_back(event.rootKeys[1]);
    }
    else if (event.kind == KeyEventKind::ReplaceRootKey)
    {
      for (std::size_t slot = 0; slot < state.keys.size(); ++slot)
      {
        if (state.keys[slot] == event.subject)
        {
          state.keys[slot] = event.addedKey;
          state.keySources[slot] = index;
        }
      }
      state.everKeys.push_back(event.addedKey);
    }
  }
  return state;
}

[[nodiscard]] std::size_t RootKeySlot(const RootState& _state, const Crypto::Hash256& _key) noexcept
{
  if (!_state.hasInception)
  {
    return NO_EVENT;
  }
  for (std::size_t slot = 0; slot < _state.keys.size(); ++slot)
  {
    if (_state.keys[slot] == _key)
    {
      return slot;
    }
  }
  return NO_EVENT;
}

[[nodiscard]] std::size_t FindIn(const JudgedLog& _log, const Crypto::Hash256& _id) noexcept
{
  const auto found = std::lower_bound(_log.events.begin(), _log.events.end(), _id,
                                      [](const KeyEvent& _event, const Crypto::Hash256& _wanted) { return _event.id < _wanted; });
  if (found == _log.events.end() || found->id != _id)
  {
    return NO_EVENT;
  }
  return static_cast<std::size_t>(found - _log.events.begin());
}

// The event that added a device, when it counts.
[[nodiscard]] std::size_t DeviceAddedBy(const JudgedLog& _log, const std::vector<EventStanding>& _standings,
                                        const Crypto::Hash256& _device) noexcept
{
  const std::size_t index = FindIn(_log, _device);
  if (index == NO_EVENT || !CountsAs(_log, _standings, index, KeyEventKind::AddDevice))
  {
    return NO_EVENT;
  }
  return index;
}

[[nodiscard]] bool IsRemovedIn(const JudgedLog& _log, const std::vector<EventStanding>& _standings, const Crypto::Hash256& _device) noexcept
{
  for (std::size_t index = 0; index < _log.events.size(); ++index)
  {
    if (Removes(_log, _standings, index) && _log.events[index].subject == _device)
    {
      return true;
    }
  }
  return false;
}

[[nodiscard]] bool NamesHeirFor(const KeyEvent& _event, const Crypto::Hash256& _removedDevice) noexcept
{
  if (_event.subject != _removedDevice)
  {
    return false;
  }
  return _event.kind == KeyEventKind::NameHeir || (_event.kind == KeyEventKind::Remove && _event.namesHeir);
}

// Whether a later naming of an heir for the same device, which had seen this one and counts, has taken its place.
[[nodiscard]] bool IsHeirRenamed(const JudgedLog& _log, const std::vector<EventStanding>& _standings, std::size_t _naming) noexcept
{
  for (std::size_t index = 0; index < _log.events.size(); ++index)
  {
    if (CountsAs(_log, _standings, index, KeyEventKind::NameHeir) && _log.events[index].subject == _log.events[_naming].subject &&
        index != _naming && TestBit(PastOf(_log, index), _naming))
    {
      return true;
    }
  }
  return false;
}

[[nodiscard]] Heir HeirIn(const JudgedLog& _log, const std::vector<EventStanding>& _standings,
                          const Crypto::Hash256& _removedDevice) noexcept
{
  Heir heir;
  // The events are in the order of their hashes, so of two equal starts the first met has the lower hash.
  for (std::size_t index = 0; index < _log.events.size(); ++index)
  {
    const KeyEvent& event = _log.events[index];
    if (_standings[index] != EventStanding::Counts || !NamesHeirFor(event, _removedDevice))
    {
      continue;
    }
    if (DeviceAddedBy(_log, _standings, event.heir) == NO_EVENT || IsHeirRenamed(_log, _standings, index))
    {
      continue;
    }
    if (!heir.isNamed || event.heirStart.number < heir.start.number)
    {
      heir.isNamed = true;
      heir.device = event.heir;
      heir.start = event.heirStart;
      heir.namedBy = index;
    }
  }
  return heir;
}

// The lowest cut any removal of the device states, by its number: UINT64_MAX when none counts.
[[nodiscard]] std::uint64_t LowestRemovalCut(const JudgedLog& _log, const std::vector<EventStanding>& _standings,
                                             const Crypto::Hash256& _device) noexcept
{
  std::uint64_t lowest = UINT64_MAX;
  for (std::size_t index = 0; index < _log.events.size(); ++index)
  {
    if (Removes(_log, _standings, index) && _log.events[index].subject == _device && _log.events[index].link.number < lowest)
    {
      lowest = _log.events[index].link.number;
    }
  }
  return lowest;
}

[[nodiscard]] bool IsKnownKey(const RootState& _state, const Crypto::Hash256& _key) noexcept
{
  return std::find(_state.everKeys.begin(), _state.everKeys.end(), _key) != _state.everKeys.end();
}

// Whether nobody decides what `_removedDevice` decided: its line of heirs ends at a removed device without an heir, or
// comes back to a device it has passed.
[[nodiscard]] bool IsLineFrozen(const JudgedLog& _log, const std::vector<EventStanding>& _standings,
                                const Crypto::Hash256& _removedDevice) noexcept
{
  std::vector<Crypto::Hash256> passed{_removedDevice};
  for (;;)
  {
    const Heir heir = HeirIn(_log, _standings, passed.back());
    if (!heir.isNamed || std::find(passed.begin(), passed.end(), heir.device) != passed.end())
    {
      return true;
    }
    if (!IsRemovedIn(_log, _standings, heir.device))
    {
      return false;
    }
    passed.push_back(heir.device);
  }
}

// A device may be named as an heir when it is yours, is not removed and is not the device it takes over from.
[[nodiscard]] bool MayBeHeir(const JudgedLog& _log, const std::vector<EventStanding>& _standings, const KeyEvent& _event) noexcept
{
  return _event.heir != _event.subject && DeviceAddedBy(_log, _standings, _event.heir) != NO_EVENT &&
         !IsRemovedIn(_log, _standings, _event.heir);
}

// Rule 2's first half: whether the signers of `_event` had the authority to sign it, according to its past. `_standings`
// is that past, judged as a log of its own. Sets where the authority came from.
[[nodiscard]] bool IsAuthorized(const JudgedLog& _log, const Workings& _workings, std::size_t _index,
                                const std::vector<EventStanding>& _standings, bool _isPastContested, const Crypto::Hash256& _identity,
                                std::size_t& _outSource, std::size_t& _outSubjectSource) noexcept
{
  _outSubjectSource = NO_EVENT;
  const KeyEvent& event = _log.events[_index];
  _outSource = NO_EVENT;
  if (event.kind == KeyEventKind::Inception)
  {
    // The identity is the hash of its first event, and that event has no past.
    const bool hasNoPast =
      std::all_of(PastOf(_log, _index), PastOf(_log, _index) + _log.wordCount, [](std::uint64_t _word) { return _word == 0; });
    return event.id == _identity && hasNoPast && event.rootKeys[0] != event.rootKeys[1];
  }

  const RootState roots = FoldRoots(_log, _workings, _standings);
  if (!roots.hasInception)
  {
    return false;
  }

  if (event.kind == KeyEventKind::Suspend)
  {
    // Any one interactive device of yours, and a suspended one too: a suspension takes nothing from the suspended
    // device's own key events (rule 3).
    const std::size_t signerAdd = DeviceAddedBy(_log, _standings, event.signer);
    if (signerAdd == NO_EVENT || !_log.events[signerAdd].isInteractive || IsRemovedIn(_log, _standings, event.signer))
    {
      return false;
    }
    _outSource = signerAdd;
    return DeviceAddedBy(_log, _standings, event.subject) != NO_EVENT;
  }

  // Everything else rests on root authority, and none of that proceeds while the identity is contested (rule 6),
  // except the switch that ends the contest.
  if (_isPastContested && event.kind != KeyEventKind::Switch)
  {
    return false;
  }
  const std::size_t slot = RootKeySlot(roots, event.signer);
  if (slot == NO_EVENT)
  {
    return false;
  }
  _outSource = roots.keySources[slot];

  switch (event.kind)
  {
  case KeyEventKind::AddDevice:
  case KeyEventKind::LowerTimeFloor:
  case KeyEventKind::StateAlgorithms:
  case KeyEventKind::RotateRecoveryKey:
    return true;
  case KeyEventKind::Lift:
  case KeyEventKind::AcceptHeld:
    return DeviceAddedBy(_log, _standings, event.subject) != NO_EVENT;
  case KeyEventKind::Remove:
    if (DeviceAddedBy(_log, _standings, event.subject) == NO_EVENT)
    {
      return false;
    }
    // The heir's start is never above the cut.
    return !event.namesHeir || (MayBeHeir(_log, _standings, event) && event.heirStart.number <= event.link.number);
  case KeyEventKind::NameHeir:
    // For a removed device that nobody decides for: it has no heir, or its line of heirs ends at a removed device or
    // in a circle. An heir whose line still works is not replaced.
    return IsRemovedIn(_log, _standings, event.subject) && IsLineFrozen(_log, _standings, event.subject) &&
           MayBeHeir(_log, _standings, event) && event.heirStart.number <= LowestRemovalCut(_log, _standings, event.subject);
  case KeyEventKind::ReplaceRootKey:
  {
    // The other root key removes the old key and adds a new one, which was never a root key before.
    const std::size_t subjectSlot = RootKeySlot(roots, event.subject);
    if (event.subject == event.signer || subjectSlot == NO_EVENT || IsKnownKey(roots, event.addedKey))
    {
      return false;
    }
    _outSubjectSource = roots.keySources[subjectSlot];
    return true;
  }
  case KeyEventKind::Switch:
    // The fallback key that was committed to, and a root key of the past the switch rests on. From here on the switch
    // stands on the fallback key alone: its authority comes from the event that committed to that key, and not from
    // the event that made the signing key a root key. So what voids that event later does not reach the switch
    // (ADR-149): whoever signs such an event has no fallback key.
    _outSource = roots.commitmentSource;
    return event.fallbackKey == roots.fallbackCommitment && event.rootKeys[0] != event.rootKeys[1];
  case KeyEventKind::Inception:
  case KeyEventKind::Suspend:
    break;
  }
  return false;
}

// Whether `_challenger` voids `_event` if it counts.
[[nodiscard]] bool Challenges(const JudgedLog& _log, const Workings& _workings, std::size_t _challenger, std::size_t _event) noexcept
{
  if (_challenger == _event)
  {
    return false;
  }
  const KeyEvent& challenger = _log.events[_challenger];
  const KeyEvent& event = _log.events[_event];
  const bool hadSeen = TestBit(PastOf(_log, _challenger), _event);
  if (challenger.kind == KeyEventKind::Switch)
  {
    // Rule 7: a switch voids every event that rests on root authority, that it does not name and that does not rest
    // on it. Naming a switch is not being after it: anyone who has seen a switch can name it (ADR-033). Two switches
    // of which neither names the other or rests on it void each other: those are the contradictory ones.
    return RestsOnRootAuthority(event.kind) && !hadSeen && !RestsOn(_log, _workings, _event, _challenger);
  }
  if (challenger.kind == KeyEventKind::ReplaceRootKey)
  {
    // Rule 3: when a root key is removed, every key event it signed that the removal had not seen is void. A switch
    // is not among them: it voids what it had not seen, this removal included (rule 7).
    if (RestsOnRootAuthority(event.kind) && event.kind != KeyEventKind::Switch && event.signer == challenger.subject && !hadSeen)
    {
      return true;
    }
    // Two replacements of one root key: the one with the lower hash stands (ADR-032), whether or not either names the
    // other. Then the replacements of one key are in one order, and no three of them can each be void beside the
    // next. Whether they replace the key as the same event made it is looked at once that is known.
    if (event.kind != KeyEventKind::ReplaceRootKey || event.subject != challenger.subject)
    {
      return false;
    }
    return challenger.id < event.id;
  }
  // Rule 3: when a device is removed, every key event it signed that the removal had not seen is void.
  return challenger.kind == KeyEventKind::Remove && event.kind == KeyEventKind::Suspend && event.signer == challenger.subject && !hadSeen;
}

enum class Settled : std::uint8_t
{
  NotYet,
  Counts,
  Void
};

// Settles what it can: an event is void when what its authority came from is void or when an event that counts voids
// it, and it counts when neither can happen any more. Returns whether everything is settled.
[[nodiscard]] bool SettleWhatFollows(const Workings& _workings, const std::vector<std::size_t>& _candidates,
                                     std::vector<Settled>& _settled) noexcept
{
  bool hasChanged = true;
  bool isAllSettled = false;
  while (hasChanged)
  {
    hasChanged = false;
    isAllSettled = true;
    for (const std::size_t index : _candidates)
    {
      if (_settled[index] != Settled::NotYet)
      {
        continue;
      }
      const std::size_t source = _workings.source[index];
      bool isVoid = source != NO_EVENT && _settled[source] == Settled::Void;
      bool isOpen = source != NO_EVENT && _settled[source] == Settled::NotYet;
      for (const std::size_t challenger : _workings.challengers[index])
      {
        isVoid = isVoid || _settled[challenger] == Settled::Counts;
        isOpen = isOpen || _settled[challenger] == Settled::NotYet;
      }
      if (isVoid)
      {
        _settled[index] = Settled::Void;
        hasChanged = true;
      }
      else if (!isOpen)
      {
        _settled[index] = Settled::Counts;
        hasChanged = true;
      }
      else
      {
        isAllSettled = false;
      }
    }
  }
  return isAllSettled;
}

// Judges the events of `_within` as a log of its own: `_within` is a past, or everything that is judged. Every event
// in it already has its `isAuthorized`. Events outside it are left Incomplete, which is "not there". `_outIsSpent`, when
// it is asked for, is set for the events that can be left out.
[[nodiscard]] std::vector<EventStanding> JudgeWithin(const JudgedLog& _log, const Workings& _workings, const Mask& _within,
                                                     bool& _outIsContested, std::vector<std::uint8_t>* _outIsSpent) noexcept
{
  const std::size_t eventCount = _log.events.size();
  std::vector<EventStanding> standings(eventCount, EventStanding::Incomplete);
  std::vector<std::size_t> candidates;
  for (const std::size_t index : _workings.order)
  {
    if (!TestBit(_within.data(), index))
    {
      continue;
    }
    if (_workings.isAuthorized[index] != 0)
    {
      candidates.push_back(index);
    }
    else
    {
      standings[index] = EventStanding::NotAuthorized;
    }
  }

  std::vector<std::uint8_t> isForcedVoid(eventCount, 0);
  std::vector<std::size_t> contesting;

  // Rules 3, 4, 6 and 7. What settles, settles. What is left is a circle of removals of root keys or of switches, each
  // void if another counts: those are the contradictory events of rules 6 and 7, and they are void. While the identity is contested, nothing that
  // rests on root authority counts unless every contradictory event had seen it (ADR-032), and that can unsettle what
  // a now-void event had voided, so the whole is settled again until nothing more is forced.
  // Rule 6: contested until the fallback key is used. A switch that stands and had seen a contesting event ends that
  // contest for itself and for everything that had seen the switch.
  std::vector<std::uint8_t> isFrozen(eventCount, 0);
  std::vector<Settled> settled;
  const auto isEndedFor = [&](std::size_t _contesting, std::size_t _event)
  {
    return std::any_of(candidates.begin(), candidates.end(),
                       [&](std::size_t _switch)
                       {
                         return _log.events[_switch].kind == KeyEventKind::Switch && settled[_switch] == Settled::Counts &&
                                TestBit(PastOf(_log, _switch), _contesting) &&
                                (_switch == _event || RestsOn(_log, _workings, _event, _switch));
                       });
  };
  for (;;)
  {
    // An event that is not a candidate voids nothing: it does not count.
    settled.assign(eventCount, Settled::Void);
    for (const std::size_t index : candidates)
    {
      if (isForcedVoid[index] == 0)
      {
        settled[index] = Settled::NotYet;
      }
    }
    bool hasForcedMore = false;
    while (!SettleWhatFollows(_workings, candidates, settled))
    {
      // The open removals of root keys and switches that are on a circle: each waits for an open one, which voids it or
      // which its authority comes from, and an open one waits for it, all the way round. One that only waits for a
      // circle is not on it, and settles once the circle is void.
      std::vector<std::size_t> circle;
      for (const std::size_t index : candidates)
      {
        if (settled[index] == Settled::NotYet &&
            (_log.events[index].kind == KeyEventKind::ReplaceRootKey || _log.events[index].kind == KeyEventKind::Switch))
        {
          circle.push_back(index);
        }
      }
      const auto isOnCircle = [&](std::size_t _index) { return std::find(circle.begin(), circle.end(), _index) != circle.end(); };
      for (bool hasPruned = true; hasPruned;)
      {
        hasPruned = false;
        for (std::size_t place = 0; place < circle.size();)
        {
          const std::size_t index = circle[place];
          const bool waitsForCircle = isOnCircle(_workings.source[index]) ||
                                      std::any_of(_workings.challengers[index].begin(), _workings.challengers[index].end(), isOnCircle);
          const bool isWaitedFor =
            std::any_of(circle.begin(), circle.end(),
                        [&](std::size_t _other)
                        {
                          return _workings.source[_other] == index ||
                                 std::find(_workings.challengers[_other].begin(), _workings.challengers[_other].end(), index) !=
                                   _workings.challengers[_other].end();
                        });
          if (waitsForCircle && isWaitedFor)
          {
            ++place;
          }
          else
          {
            circle.erase(circle.begin() + static_cast<std::ptrdiff_t>(place));
            hasPruned = true;
          }
        }
      }
      const bool hasFoundCircle = !circle.empty();
      for (const std::size_t index : circle)
      {
        contesting.push_back(index);
        isForcedVoid[index] = 1;
      }
      for (const std::size_t index : candidates)
      {
        // Nothing is left open for ever: what no circle explains is void as well.
        if (isForcedVoid[index] != 0 || (!hasFoundCircle && settled[index] == Settled::NotYet))
        {
          isForcedVoid[index] = 1;
          settled[index] = Settled::Void;
        }
      }
      hasForcedMore = true;
    }
    for (const std::size_t index : candidates)
    {
      if (isForcedVoid[index] != 0 || !RestsOnRootAuthority(_log.events[index].kind))
      {
        continue;
      }
      const bool isUnseen = std::any_of(contesting.begin(), contesting.end(), [&](std::size_t _contesting)
                                        { return !TestBit(PastOf(_log, _contesting), index) && !isEndedFor(_contesting, index); });
      if (isUnseen)
      {
        isFrozen[index] = 1;
        isForcedVoid[index] = 1;
        hasForcedMore = true;
      }
    }
    if (!hasForcedMore)
    {
      break;
    }
  }

  for (const std::size_t index : candidates)
  {
    standings[index] = settled[index] == Settled::Counts ? EventStanding::Counts : EventStanding::Void;
  }

  _outIsContested = std::any_of(contesting.begin(), contesting.end(),
                                [&](std::size_t _contesting)
                                {
                                  return std::none_of(candidates.begin(), candidates.end(),
                                                      [&](std::size_t _switch)
                                                      {
                                                        return _log.events[_switch].kind == KeyEventKind::Switch &&
                                                               settled[_switch] == Settled::Counts &&
                                                               TestBit(PastOf(_log, _switch), _contesting);
                                                      });
                                });

  // While the identity is contested a removal of a device stays in force (ADR-032): one that its own past authorized
  // and that is void for no other reason than the contest. Otherwise contesting the identity would bring back every
  // device removed since the two sides parted. A switch that ends the contest ends this too. The same holds for a
  // replacement of a root key that is not itself contesting (ADR-033): the keys stay as they are, and what it voided
  // by not naming it stays void.
  for (const std::size_t index : candidates)
  {
    const KeyEventKind kind = _log.events[index].kind;
    const bool takesAway = kind == KeyEventKind::Remove || kind == KeyEventKind::ReplaceRootKey;
    if (settled[index] == Settled::Counts || !takesAway || std::find(contesting.begin(), contesting.end(), index) != contesting.end())
    {
      continue;
    }
    const bool isChallenged = std::any_of(_workings.challengers[index].begin(), _workings.challengers[index].end(),
                                          [&](std::size_t _challenger) { return settled[_challenger] == Settled::Counts; });
    const std::size_t source = _workings.source[index];
    const bool isSourceLostToContest = source != NO_EVENT && (settled[source] == Settled::Counts || isFrozen[source] != 0 ||
                                                              std::find(contesting.begin(), contesting.end(), source) != contesting.end());
    if (_outIsContested && !isChallenged && isSourceLostToContest)
    {
      standings[index] = EventStanding::Kept;
    }
  }

  // Rule 3 holds for a kept removal as for one that counts: what the removed device or key signed that the removal
  // does not name is void, and by rule 4 so is what rests on that. The candidates are in an order that puts every
  // event after what it rests on.
  for (const std::size_t index : candidates)
  {
    const std::size_t source = _workings.source[index];
    const bool isSourceVoided = source != NO_EVENT && settled[source] == Settled::Counts && standings[source] == EventStanding::Void;
    if (standings[index] == EventStanding::Counts &&
        (isSourceVoided || std::any_of(_workings.challengers[index].begin(), _workings.challengers[index].end(),
                                       [&](std::size_t _challenger) { return standings[_challenger] == EventStanding::Kept; })))
    {
      standings[index] = EventStanding::Void;
    }
  }

  if (_outIsSpent != nullptr)
  {
    // What can be left out (ADR-033). An event nobody had the authority to sign. A void suspension: nothing rests on
    // a suspension. And an event that rests on root authority and is void because an event that counts voids it, or
    // because what it rests on can be left out. What is void because of a contest stays: a contesting event is what
    // the contest is known by, and the rest is what the switch that ends it has to see.
    std::vector<std::uint8_t>& isSpent = *_outIsSpent;
    isSpent.assign(eventCount, 0);
    std::vector<std::uint8_t> isLost(eventCount, 0);
    for (const std::size_t index : _workings.order)
    {
      if (!TestBit(_within.data(), index))
      {
        continue;
      }
      if (standings[index] == EventStanding::NotAuthorized)
      {
        isSpent[index] = 1;
        isLost[index] = 1;
        continue;
      }
      if (standings[index] != EventStanding::Void || std::find(contesting.begin(), contesting.end(), index) != contesting.end())
      {
        continue;
      }
      // A replacement of a root key is not left out because another replacement voids it. Which of them stands is
      // worked out among themselves, and a holder that had dropped one would work it out from fewer. It is lost all
      // the same: what the key it added has signed rests on it, is of the layer below, and can be left out.
      const std::size_t source = _workings.source[index];
      const bool isReplacement = _log.events[index].kind == KeyEventKind::ReplaceRootKey;
      bool isVoidedByReplacement = false;
      bool isVoidedByOther = false;
      for (const std::size_t challenger : _workings.challengers[index])
      {
        if (standings[challenger] == EventStanding::Counts || standings[challenger] == EventStanding::Kept)
        {
          const bool isBetweenReplacements = isReplacement && _log.events[challenger].kind == KeyEventKind::ReplaceRootKey;
          isVoidedByReplacement = isVoidedByReplacement || isBetweenReplacements;
          isVoidedByOther = isVoidedByOther || !isBetweenReplacements;
        }
      }
      const bool isSourceSpent = source != NO_EVENT && isSpent[source] != 0;
      const bool isSourceLost = source != NO_EVENT && isLost[source] != 0;
      const bool isSuspension = _log.events[index].kind == KeyEventKind::Suspend;
      isLost[index] = isSuspension || isSourceLost || isVoidedByOther || isVoidedByReplacement ? 1 : 0;
      isSpent[index] = isSuspension || isVoidedByOther || (isReplacement ? isSourceSpent : isSourceLost) ? 1 : 0;
    }
  }
  return standings;
}

// The suspensions of its subject that a lift or an acceptance reaches, and those a removal keeps, are in its past
// like the events it names.
[[nodiscard]] bool ReachesOrKeeps(const KeyEvent& _event, const KeyEvent& _suspension) noexcept
{
  if (_suspension.kind != KeyEventKind::Suspend)
  {
    return false;
  }
  if (_event.kind == KeyEventKind::Remove)
  {
    return _suspension.signer == _event.subject &&
           std::find(_event.keeps.begin(), _event.keeps.end(), _suspension.id) != _event.keeps.end();
  }
  if ((_event.kind != KeyEventKind::Lift && _event.kind != KeyEventKind::AcceptHeld) || _suspension.subject != _event.subject)
  {
    return false;
  }
  return std::any_of(_event.reaches.begin(), _event.reaches.end(), [&](const SuspensionReach& _reach)
                     { return _reach.signer == _suspension.signer && _suspension.number <= _reach.number; });
}

// Sorts the events by id, finds the past of each and puts every event after its past. An event that rests on one that
// is not given or not judged is left out of the order, and so is every event of a layer that is over its ceiling.
[[nodiscard]] bool Arrange(std::span<const KeyEvent> _events, JudgedLog& _log, Workings& _workings) noexcept
{
  const std::size_t eventCount = _events.size();
  _log.events.assign(_events.begin(), _events.end());
  std::sort(_log.events.begin(), _log.events.end(), [](const KeyEvent& _left, const KeyEvent& _right) { return _left.id < _right.id; });
  for (std::size_t index = 1; index < eventCount; ++index)
  {
    if (_log.events[index - 1].id == _log.events[index].id)
    {
      return false;
    }
  }

  _log.wordCount = (eventCount + WORD_BITS - 1) / WORD_BITS;
  _log.ancestors.assign(eventCount * _log.wordCount, 0);
  _log.standings.assign(eventCount, EventStanding::Incomplete);
  _log.isSpent.assign(eventCount, 0);

  // One device has only so many suspensions in force (ADR-033). Of all it signed that are given, those with the
  // lowest numbers stay; the events are in the order of their hashes, so of equal numbers the lower hash stays. The
  // rest are not judged and do not count toward the ceiling of their layer, so that one device's flood, arriving at
  // once, does not put the layer over it.
  _workings.isSurplus.assign(eventCount, 0);
  std::vector<std::size_t> suspensions;
  for (std::size_t index = 0; index < eventCount; ++index)
  {
    if (_log.events[index].kind == KeyEventKind::Suspend)
    {
      suspensions.push_back(index);
    }
  }
  std::stable_sort(suspensions.begin(), suspensions.end(),
                   [&](std::size_t _left, std::size_t _right)
                   {
                     const KeyEvent& left = _log.events[_left];
                     const KeyEvent& right = _log.events[_right];
                     return left.signer != right.signer ? left.signer < right.signer : left.number < right.number;
                   });
  std::size_t inForce = 0;
  for (std::size_t place = 0; place < suspensions.size(); ++place)
  {
    inForce = place != 0 && _log.events[suspensions[place - 1]].signer == _log.events[suspensions[place]].signer ? inForce + 1 : 1;
    _workings.isSurplus[suspensions[place]] = inForce > SUSPENSIONS_PER_DEVICE_CEILING ? 1 : 0;
  }

  std::array<std::size_t, KEY_EVENT_LAYER_COUNT> layerSizes{};
  for (std::size_t index = 0; index < eventCount; ++index)
  {
    layerSizes[LayerOf(_log.events[index].kind)] += _workings.isSurplus[index] != 0 ? 0u : 1u;
  }
  for (std::size_t layer = 0; layer < KEY_EVENT_LAYER_COUNT; ++layer)
  {
    if (layerSizes[layer] > KEY_EVENT_LAYER_CEILINGS[layer])
    {
      _log.isLayerOverCeiling[layer] = true;
      _log.fault = LogFault::LayerOverCeiling;
    }
  }

  // What each event rests on. One that rests on an event that is not given can never be placed.
  std::vector<std::vector<std::size_t>>& restsOn = _workings.restsOn;
  restsOn.assign(eventCount, {});
  std::vector<std::uint8_t> isLeftOut(eventCount, 0);
  for (std::size_t index = 0; index < eventCount; ++index)
  {
    const KeyEvent& event = _log.events[index];
    isLeftOut[index] = _log.isLayerOverCeiling[LayerOf(event.kind)] || _workings.isSurplus[index] != 0 ? 1 : 0;
    const std::array<Crypto::Hash256, 2> devices{event.signer, event.subject};
    const std::span<const Crypto::Hash256> rests =
      event.kind == KeyEventKind::Suspend ? std::span<const Crypto::Hash256>(devices) : event.restsOn;
    restsOn[index].reserve(rests.size());
    for (const Crypto::Hash256& name : rests)
    {
      const std::size_t rested = FindIn(_log, name);
      if (rested == NO_EVENT || rested == index)
      {
        isLeftOut[index] = 1;
      }
      else
      {
        restsOn[index].push_back(rested);
      }
    }
  }

  // Each pass finds every event whose rests are all found, and gathers what it rests on all the way down. An event
  // on a circle is never found: real hashes do not allow one, made-up input might.
  std::vector<std::uint64_t>& rests = _workings.rests;
  rests.assign(eventCount * _log.wordCount, 0);
  std::vector<std::uint8_t> isJudged(eventCount, 0);
  bool hasFound = true;
  while (hasFound)
  {
    hasFound = false;
    for (std::size_t index = 0; index < eventCount; ++index)
    {
      if (isJudged[index] != 0 || isLeftOut[index] != 0 ||
          !std::all_of(restsOn[index].begin(), restsOn[index].end(), [&](std::size_t _rested) { return isJudged[_rested] != 0; }))
      {
        continue;
      }
      std::uint64_t* row = rests.data() + index * _log.wordCount;
      for (const std::size_t rested : restsOn[index])
      {
        const std::uint64_t* below = rests.data() + rested * _log.wordCount;
        for (std::size_t word = 0; word < _log.wordCount; ++word)
        {
          row[word] |= below[word];
        }
        SetBit(row, rested);
      }
      isJudged[index] = 1;
      hasFound = true;
    }
  }

  // The past of each: what it rests on, all the way down, and what it names beside that. Not what a named event rests
  // on: whether that is held would then decide what the event had seen, and holders that had dropped different events
  // would judge differently. A name that is not among the judged events is not there, and neither is the name of a
  // suspension: a root key says which suspensions it reaches or keeps, and that is all it says of them.
  std::vector<std::vector<std::size_t>> named(eventCount);
  for (std::size_t index = 0; index < eventCount; ++index)
  {
    if (isJudged[index] == 0)
    {
      continue;
    }
    const KeyEvent& event = _log.events[index];
    std::uint64_t* past = _log.ancestors.data() + index * _log.wordCount;
    std::copy_n(rests.data() + index * _log.wordCount, _log.wordCount, past);
    const auto take = [&](std::size_t _seen)
    {
      if (TestBit(past, _seen))
      {
        return;
      }
      named[index].push_back(_seen);
      SetBit(past, _seen);
    };
    // A suspension and the inception say nothing of what their signers had seen.
    if (event.kind == KeyEventKind::Suspend || event.kind == KeyEventKind::Inception)
    {
      continue;
    }
    for (const Crypto::Hash256& name : event.hadSeen)
    {
      const std::size_t seen = FindIn(_log, name);
      if (seen != NO_EVENT && seen != index && isJudged[seen] != 0 && _log.events[seen].kind != KeyEventKind::Suspend)
      {
        take(seen);
      }
    }
    if (event.kind == KeyEventKind::Remove || event.kind == KeyEventKind::Lift || event.kind == KeyEventKind::AcceptHeld)
    {
      for (std::size_t other = 0; other < eventCount; ++other)
      {
        if (isJudged[other] != 0 && ReachesOrKeeps(event, _log.events[other]))
        {
          take(other);
        }
      }
    }
  }
  for (KeyEvent& event : _log.events)
  {
    event.restsOn = {};
    event.hadSeen = {};
    event.reaches = {};
    event.keeps = {};
  }

  // Each pass places every event whose past is placed. Names can only make a circle in made-up input, and then the
  // events on it are not placed.
  std::vector<std::uint8_t> isPlaced(eventCount, 0);
  bool hasPlaced = true;
  while (hasPlaced)
  {
    hasPlaced = false;
    for (std::size_t index = 0; index < eventCount; ++index)
    {
      if (isPlaced[index] != 0 || isJudged[index] == 0)
      {
        continue;
      }
      const bool isPastPlaced =
        std::all_of(restsOn[index].begin(), restsOn[index].end(), [&](std::size_t _rested) { return isPlaced[_rested] != 0; }) &&
        std::all_of(named[index].begin(), named[index].end(), [&](std::size_t _seen) { return isPlaced[_seen] != 0; });
      if (isPastPlaced)
      {
        isPlaced[index] = 1;
        _workings.order.push_back(index);
        hasPlaced = true;
      }
    }
  }
  // An event that names one on such a circle is not placed either, so nothing placed has an unplaced event in its past.
  return true;
}

} // namespace

JudgedLog JudgeLog(std::span<const KeyEvent> _events, const Crypto::Hash256& _identity) noexcept
{
  JudgedLog judged;
  if (_events.size() > KEY_EVENT_CEILING)
  {
    judged.fault = LogFault::TooManyEvents;
    return judged;
  }
  Workings workings;
  workings.order.reserve(_events.size());
  if (!Arrange(_events, judged, workings))
  {
    judged = JudgedLog{};
    judged.fault = LogFault::DuplicateEvent;
    return judged;
  }

  const std::size_t eventCount = judged.events.size();
  workings.isAuthorized.assign(eventCount, 0);
  workings.source.assign(eventCount, NO_EVENT);
  workings.subjectSource.assign(eventCount, NO_EVENT);
  workings.challengers.assign(eventCount, {});
  for (const std::size_t event : workings.order)
  {
    for (const std::size_t challenger : workings.order)
    {
      if (Challenges(judged, workings, challenger, event))
      {
        workings.challengers[event].push_back(challenger);
      }
    }
  }

  // Rule 1: each event's authority, from what it rests on alone (ADR-033), and not from what else it says it had
  // seen: those names may be missing, and an event's authority must not depend on what its holder has dropped. The
  // order puts everything an event rests on before the event.
  Mask within(judged.wordCount, 0);
  for (const std::size_t index : workings.order)
  {
    const std::uint64_t* past = workings.rests.data() + index * judged.wordCount;
    within.assign(past, past + judged.wordCount);
    bool isPastContested = false;
    const std::vector<EventStanding> pastStandings = JudgeWithin(judged, workings, within, isPastContested, nullptr);
    std::size_t source = NO_EVENT;
    std::size_t subjectSource = NO_EVENT;
    workings.isAuthorized[index] =
      IsAuthorized(judged, workings, index, pastStandings, isPastContested, _identity, source, subjectSource) ? 1 : 0;
    // What nobody had the authority to sign is refused for good, so nothing rests on it: otherwise a holder that was
    // given both at once would keep both, and one that was given them apart neither.
    for (const std::size_t rested : workings.restsOn[index])
    {
      if (workings.isAuthorized[rested] == 0)
      {
        workings.isAuthorized[index] = 0;
      }
    }
    workings.source[index] = source;
    workings.subjectSource[index] = subjectSource;
    // A removal that the event's own authority had seen is answered already: a switch that names a key again after
    // its removal gives it back, and what the key signs from then on is not what the removal voids.
    if (source != NO_EVENT)
    {
      std::erase_if(workings.challengers[index], [&](std::size_t _challenger) { return TestBit(PastOf(judged, source), _challenger); });
    }
  }

  // Two replacements of one key only stand against each other when they replace it as the same event made it a root
  // key. A key that a switch names again is a root key anew, and its replacement then is not the one from before.
  for (const std::size_t index : workings.order)
  {
    if (judged.events[index].kind == KeyEventKind::ReplaceRootKey)
    {
      std::erase_if(workings.challengers[index],
                    [&](std::size_t _challenger)
                    {
                      return judged.events[_challenger].kind == KeyEventKind::ReplaceRootKey &&
                             judged.events[_challenger].subject == judged.events[index].subject &&
                             workings.subjectSource[_challenger] != workings.subjectSource[index];
                    });
    }
  }

  within.assign(judged.wordCount, 0);
  for (const std::size_t index : workings.order)
  {
    SetBit(within.data(), index);
  }
  judged.standings = JudgeWithin(judged, workings, within, judged.isContested, &judged.isSpent);

  for (std::size_t index = 0; index < eventCount; ++index)
  {
    if (workings.isSurplus[index] != 0)
    {
      judged.standings[index] = EventStanding::Surplus;
      judged.isSpent[index] = 1;
    }
  }

  // What an event that stays rests on stays too, void or not: without it the event would wait for ever. Going through
  // the order backwards meets every event before what it rests on.
  for (std::size_t place = workings.order.size(); place-- > 0;)
  {
    const std::size_t index = workings.order[place];
    if (judged.isSpent[index] == 0)
    {
      for (const std::size_t rested : workings.restsOn[index])
      {
        judged.isSpent[rested] = 0;
      }
    }
  }

  const RootState roots = FoldRoots(judged, workings, judged.standings);
  judged.hasInception = roots.hasInception;
  judged.rootKeys = roots.keys;
  judged.fallbackCommitment = roots.fallbackCommitment;
  return judged;
}

std::size_t LayerOf(KeyEventKind _kind) noexcept
{
  switch (_kind)
  {
  case KeyEventKind::Inception:
  case KeyEventKind::Switch:
    return 0;
  case KeyEventKind::ReplaceRootKey:
    return 1;
  case KeyEventKind::Suspend:
    return 3;
  case KeyEventKind::AddDevice:
  case KeyEventKind::Lift:
  case KeyEventKind::Remove:
  case KeyEventKind::NameHeir:
  case KeyEventKind::LowerTimeFloor:
  case KeyEventKind::AcceptHeld:
  case KeyEventKind::StateAlgorithms:
  case KeyEventKind::RotateRecoveryKey:
    break;
  }
  return 2;
}

bool IsRemovalInForce(const JudgedLog& _log, std::size_t _event) noexcept
{
  return _event < _log.events.size() && Removes(_log, _log.standings, _event);
}

std::size_t FindEvent(const JudgedLog& _log, const Crypto::Hash256& _id) noexcept
{
  return FindIn(_log, _id);
}

bool HasSeen(const JudgedLog& _log, std::size_t _later, std::size_t _earlier) noexcept
{
  return _later < _log.events.size() && _earlier < _log.events.size() && TestBit(PastOf(_log, _later), _earlier);
}

LogPosition PositionOf(const JudgedLog& _log, std::span<const Crypto::Hash256> _names) noexcept
{
  LogPosition position;
  position.contains.assign(_log.wordCount, 0);
  for (const Crypto::Hash256& id : _names)
  {
    const std::size_t index = FindIn(_log, id);
    if (index != NO_EVENT)
    {
      SetBit(position.contains.data(), index);
    }
  }
  return position;
}

bool Contains(const LogPosition& _position, std::size_t _event) noexcept
{
  return _event / WORD_BITS < _position.contains.size() && TestBit(_position.contains.data(), _event);
}

DeviceStanding StandingOf(const JudgedLog& _log, const Crypto::Hash256& _device) noexcept
{
  DeviceStanding standing;
  const std::size_t added = FindIn(_log, _device);
  if (added == NO_EVENT || _log.events[added].kind != KeyEventKind::AddDevice)
  {
    return standing;
  }
  standing.isKnown = true;
  standing.role = _log.events[added].role;
  standing.isInteractive = _log.events[added].isInteractive;
  standing.isRented = _log.events[added].isRented;
  if (_log.standings[added] != EventStanding::Counts)
  {
    return standing;
  }
  standing.isYours = true;
  standing.isRemoved = IsRemovedIn(_log, _log.standings, _device);
  for (std::size_t index = 0; index < _log.events.size(); ++index)
  {
    if (!CountsAs(_log, _log.standings, index, KeyEventKind::Suspend) || _log.events[index].subject != _device)
    {
      continue;
    }
    // Rule 5: a lift ends only the suspensions it reaches.
    bool isLifted = false;
    for (std::size_t lift = 0; lift < _log.events.size(); ++lift)
    {
      isLifted = isLifted || (CountsAs(_log, _log.standings, lift, KeyEventKind::Lift) && _log.events[lift].subject == _device &&
                              TestBit(PastOf(_log, lift), index));
    }
    standing.isSuspended = standing.isSuspended || !isLifted;
  }
  return standing;
}

std::size_t MemberCount(const JudgedLog& _log) noexcept
{
  std::size_t count = 0;
  for (std::size_t index = 0; index < _log.events.size(); ++index)
  {
    if (CountsAs(_log, _log.standings, index, KeyEventKind::AddDevice) && !IsRemovedIn(_log, _log.standings, _log.events[index].id))
    {
      ++count;
    }
  }
  return count;
}

Heir HeirOf(const JudgedLog& _log, const Crypto::Hash256& _removedDevice) noexcept
{
  if (!IsRemovedIn(_log, _log.standings, _removedDevice))
  {
    return Heir{};
  }
  return HeirIn(_log, _log.standings, _removedDevice);
}

bool IsLosingHeir(const JudgedLog& _log, const Crypto::Hash256& _removedDevice, const Crypto::Hash256& _device) noexcept
{
  const Heir heir = HeirOf(_log, _removedDevice);
  if (!heir.isNamed || heir.device == _device)
  {
    return false;
  }
  for (std::size_t index = 0; index < _log.events.size(); ++index)
  {
    if (_log.standings[index] == EventStanding::Counts && NamesHeirFor(_log.events[index], _removedDevice) &&
        _log.events[index].heir == _device)
    {
      return true;
    }
  }
  return false;
}

std::uint64_t LoweredTimeFloor(const JudgedLog& _log) noexcept
{
  std::uint64_t lowest = UINT64_MAX;
  for (std::size_t index = 0; index < _log.events.size(); ++index)
  {
    if (CountsAs(_log, _log.standings, index, KeyEventKind::LowerTimeFloor) && _log.events[index].timeSeconds < lowest)
    {
      lowest = _log.events[index].timeSeconds;
    }
  }
  return lowest;
}

} // namespace Neuron::Rules
