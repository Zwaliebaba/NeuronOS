// Tests/RulesTests/LogHarnessTests.cpp
//
// The harness Design/Vision.md asks for: the authority rules run against every ordering. It builds every log that is
// the household plus up to LOG_HARNESS_DEPTH more events from a menu, where each new event names any set of the
// earlier ones, closed under nothing (ADR-033), and names either the household or only the inception, which is what
// a back-dated event looks like. For each log it checks what must hold whatever the ordering (ADR-032, "What the
// harness checks"), and that holders who drop what can be left out end with the same events whatever order they were
// offered them in (ADR-033). A failure prints the ordering.
#include "pch.h"
#include "Tests/RulesTests/LogWorld.h"
#include "Rules/DecidedOrder.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RulesTests
{

namespace
{

// How many events are added to the household. The build server runs depth 3 on every change, and depth 2 under the
// address sanitizer, where depth 3 takes minutes. A deeper run is made by hand with NEURON_LOG_HARNESS_DEPTH defined,
// and ADR-032 gives the figures of the last one.
#if defined(NEURON_LOG_HARNESS_DEPTH)
constexpr std::size_t LOG_HARNESS_DEPTH = NEURON_LOG_HARNESS_DEPTH;
#elif defined(__SANITIZE_ADDRESS__)
constexpr std::size_t LOG_HARNESS_DEPTH = 2;
#else
constexpr std::size_t LOG_HARNESS_DEPTH = 3;
#endif

// Up to how many added events the holders are checked. It costs some sixty judgments a log, so the build server stops
// one event short of the depth, and a run by hand sets it.
#if defined(NEURON_LOG_HARNESS_HOLDERS_DEPTH)
constexpr std::size_t HOLDERS_DEPTH = NEURON_LOG_HARNESS_HOLDERS_DEPTH;
#else
constexpr std::size_t HOLDERS_DEPTH = LOG_HARNESS_DEPTH - 1;
#endif

// A device rests an event on what made its key a root key as it judges what it has seen. A run by hand with this
// defined rests every event on everything that says it made the key one, void or not: what a made-up event may do.
// Such an event has no right to count, so that one check is left out.
#if defined(NEURON_LOG_HARNESS_RESTS_ON_EVERY_MAKER)
constexpr bool RESTS_ON_EVERY_MAKER = true;
#else
constexpr bool RESTS_ON_EVERY_MAKER = false;
#endif

using Rules::EventStanding;
using Rules::KeyEventKind;

struct MenuItem
{
  const char* name;
  Rules::KeyEvent (*make)(const Crypto::Hash256&);
};

// Devices: suspensions, lifts, removals, heirs and held work, by both root keys and by the devices themselves.
const std::array DEVICE_MENU{
  MenuItem{"phone suspends laptop at 1", [](const Crypto::Hash256& _id) { return MakeSuspend(_id, PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 1)); }},
  MenuItem{"laptop suspends phone at 1", [](const Crypto::Hash256& _id) { return MakeSuspend(_id, LAPTOP, PHONE, LinkAt(PHONE_TAG, 1)); }},
  MenuItem{"node suspends laptop at 2", [](const Crypto::Hash256& _id) { return MakeSuspend(_id, NODE, LAPTOP, LinkAt(LAPTOP_TAG, 2)); }},
  MenuItem{"key 1 lifts laptop, accepts nothing",
           [](const Crypto::Hash256& _id) { return MakeLift(_id, FIRST_KEY, LAPTOP, Rules::LiftAccepts::Nothing); }},
  MenuItem{"key 2 lifts laptop, accepts everything",
           [](const Crypto::Hash256& _id) { return MakeLift(_id, SECOND_KEY, LAPTOP, Rules::LiftAccepts::Everything); }},
  MenuItem{"key 1 removes laptop at 2",
           [](const Crypto::Hash256& _id) { return MakeRemove(_id, FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2)); }},
  MenuItem{"key 2 removes laptop at 2, heir phone from 1", [](const Crypto::Hash256& _id)
           { return MakeRemoveWithHeir(_id, SECOND_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2), PHONE, LinkAt(LAPTOP_TAG, 1)); }},
  MenuItem{"key 1 removes phone at 1, heir laptop from 1", [](const Crypto::Hash256& _id)
           { return MakeRemoveWithHeir(_id, FIRST_KEY, PHONE, LinkAt(PHONE_TAG, 1), LAPTOP, LinkAt(PHONE_TAG, 1)); }},
  MenuItem{"key 2 removes node at 1", [](const Crypto::Hash256& _id) { return MakeRemove(_id, SECOND_KEY, NODE, LinkAt(NODE_TAG, 1)); }},
  MenuItem{"key 1 names node heir of laptop from 1",
           [](const Crypto::Hash256& _id) { return MakeNameHeir(_id, FIRST_KEY, LAPTOP, NODE, LinkAt(LAPTOP_TAG, 1)); }},
  MenuItem{"key 1 accepts laptop's held work to 3",
           [](const Crypto::Hash256& _id) { return MakeAcceptHeld(_id, FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 3)); }},
  MenuItem{"key 2 adds a device",
           [](const Crypto::Hash256& _id) { return MakeAddDevice(_id, SECOND_KEY, Rules::DeviceRole::Cache, true); }},
};

// Root keys: replacements by current and by removed keys, switches, and what those do to ordinary root-key work.
const std::array ROOT_MENU{
  MenuItem{"key 1 replaces key 2 by key 3",
           [](const Crypto::Hash256& _id) { return MakeReplaceRootKey(_id, FIRST_KEY, SECOND_KEY, THIRD_KEY); }},
  MenuItem{"key 2 replaces key 1 by key 4",
           [](const Crypto::Hash256& _id) { return MakeReplaceRootKey(_id, SECOND_KEY, FIRST_KEY, FOURTH_KEY); }},
  MenuItem{"key 1 replaces key 2 by key 5",
           [](const Crypto::Hash256& _id) { return MakeReplaceRootKey(_id, FIRST_KEY, SECOND_KEY, FIFTH_KEY); }},
  MenuItem{"key 3 replaces key 1 by key 5",
           [](const Crypto::Hash256& _id) { return MakeReplaceRootKey(_id, THIRD_KEY, FIRST_KEY, FIFTH_KEY); }},
  MenuItem{"key 1 switches to keys 3 and 4",
           [](const Crypto::Hash256& _id) { return MakeSwitch(_id, FIRST_KEY, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY); }},
  MenuItem{"key 2 switches to keys 1 and 5",
           [](const Crypto::Hash256& _id) { return MakeSwitch(_id, SECOND_KEY, FALLBACK_KEY, FIRST_KEY, FIFTH_KEY, NEXT_FALLBACK_KEY); }},
  // By a key that a replacement brought in: what makes it a root key can be voided or contested by the key that signed
  // that replacement and by the key it removed (ADR-149).
  MenuItem{"key 3 switches to keys 3 and 4",
           [](const Crypto::Hash256& _id) { return MakeSwitch(_id, THIRD_KEY, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY); }},
  MenuItem{"key 1 adds a device", [](const Crypto::Hash256& _id) { return MakeAddDevice(_id, FIRST_KEY, Rules::DeviceRole::Home, true); }},
  MenuItem{"key 2 adds a device",
           [](const Crypto::Hash256& _id) { return MakeAddDevice(_id, SECOND_KEY, Rules::DeviceRole::Cache, true); }},
  MenuItem{"key 3 adds a device", [](const Crypto::Hash256& _id) { return MakeAddDevice(_id, THIRD_KEY, Rules::DeviceRole::Node, false); }},
  MenuItem{"key 2 removes laptop at 1",
           [](const Crypto::Hash256& _id) { return MakeRemove(_id, SECOND_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1)); }},
  MenuItem{"key 3 removes phone at 1", [](const Crypto::Hash256& _id) { return MakeRemove(_id, THIRD_KEY, PHONE, LinkAt(PHONE_TAG, 1)); }},
  MenuItem{"phone suspends laptop at 1", [](const Crypto::Hash256& _id) { return MakeSuspend(_id, PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 1)); }},
  MenuItem{"key 2 lifts laptop, accepts everything",
           [](const Crypto::Hash256& _id) { return MakeLift(_id, SECOND_KEY, LAPTOP, Rules::LiftAccepts::Everything); }},
  MenuItem{"key 1 lowers the time floor", [](const Crypto::Hash256& _id) { return MakeLowerTimeFloor(_id, FIRST_KEY, 50); }},
};

// The replacements of a root key, and what the keys they bring in sign.
constexpr std::size_t REPLACEMENT_DEPTH = 3;
const std::array REPLACEMENT_MENU{
  MenuItem{"key 1 replaces key 2 by key 3",
           [](const Crypto::Hash256& _id) { return MakeReplaceRootKey(_id, FIRST_KEY, SECOND_KEY, THIRD_KEY); }},
  MenuItem{"key 1 replaces key 2 by key 5",
           [](const Crypto::Hash256& _id) { return MakeReplaceRootKey(_id, FIRST_KEY, SECOND_KEY, FIFTH_KEY); }},
  MenuItem{"key 2 replaces key 1 by key 4",
           [](const Crypto::Hash256& _id) { return MakeReplaceRootKey(_id, SECOND_KEY, FIRST_KEY, FOURTH_KEY); }},
  MenuItem{"key 3 replaces key 1 by key 4",
           [](const Crypto::Hash256& _id) { return MakeReplaceRootKey(_id, THIRD_KEY, FIRST_KEY, FOURTH_KEY); }},
  MenuItem{"key 3 adds a device", [](const Crypto::Hash256& _id) { return MakeAddDevice(_id, THIRD_KEY, Rules::DeviceRole::Node, false); }},
  MenuItem{"key 5 adds a device", [](const Crypto::Hash256& _id) { return MakeAddDevice(_id, FIFTH_KEY, Rules::DeviceRole::Home, true); }},
};

[[nodiscard]] bool RestsOnRootAuthority(KeyEventKind _kind) noexcept
{
  return _kind != KeyEventKind::Inception && _kind != KeyEventKind::Suspend;
}

// What one view of the household says about everything the harness asks of it.
struct Reading
{
  std::vector<Rules::DeviceStanding> devices;
  std::vector<Rules::Admission> admissions;
  std::vector<Rules::EntryStanding> entries;
  std::array<Rules::Heir, 3> heirs{};
  Crypto::Hash256 decider{};
  bool isFrozen = false;
};

struct Explorer
{
  std::span<const MenuItem> menu;
  std::span<const MenuItem> firstOf; // What the first event is taken from.
  std::size_t depth = 0;
  // Up to how many added events the holders are checked.
  std::size_t holdersDepth = 0;
  bool isLaterHashLower = false;

  World world = Household();
  // For each added event: the added events it names, and itself, as bits.
  std::vector<std::uint32_t> pasts;
  std::vector<std::uint8_t> hasSeenHousehold;
  std::vector<const char*> names;
  std::uint64_t logCount = 0;
  std::string failure;

  const std::vector<Rules::ChainItem> laptopChain = ChainOf(LAPTOP_TAG, 4);
  const std::vector<Rules::ChainItem> phoneChain = ChainOf(PHONE_TAG, 4);
  const std::vector<Rules::ChainItem> nodeChain = ChainOf(NODE_TAG, 4);
  const std::vector<Crypto::Hash256> household = HouseholdFrontier();

  // An event can only name earlier ones. Counting upwards, no event has a lower hash than one it names; real hashes do
  // that half the time, and the rules go by the lower hash in places. So every menu is run both ways (ADR-151).
  [[nodiscard]] Crypto::Hash256 AddedId(std::size_t _slot) const noexcept
  {
    const auto slot = static_cast<std::uint32_t>(_slot);
    return Id(isLaterHashLower ? 200 - slot : 100 + slot);
  }

  [[nodiscard]] std::size_t AddedCount() const noexcept
  {
    return pasts.size();
  }

  void Fail(const char* _what)
  {
    if (!failure.empty())
    {
      return;
    }
    failure = _what;
    failure += ". The ordering, after the household:";
    for (std::size_t slot = 0; slot < AddedCount(); ++slot)
    {
      failure += "\n      " + std::to_string(slot) + ": " + names[slot];
      failure += hasSeenHousehold[slot] != 0 ? ", names the household" : ", names only the inception";
      for (std::size_t other = 0; other < slot; ++other)
      {
        if ((pasts[slot] >> other & 1u) != 0)
        {
          failure += " and " + std::to_string(other);
        }
      }
    }
  }

  void Expect(bool _holds, const char* _what)
  {
    if (!_holds)
    {
      Fail(_what);
    }
  }

  [[nodiscard]] std::span<const Rules::ChainItem> ChainFor(const Crypto::Hash256& _device) const noexcept
  {
    return _device == LAPTOP ? laptopChain : _device == PHONE ? phoneChain : nodeChain;
  }

  // Reads `_log`, which holds the first `_count` added events. What the items and entries cite is the same whatever
  // `_count` is: the household, or every added event but the last of the whole log.
  [[nodiscard]] Reading Read(const Rules::JudgedLog& _log, const std::vector<Crypto::Hash256>& _late)
  {
    Reading reading;
    for (const Draft& draft : world.drafts)
    {
      if (draft.event.kind == KeyEventKind::AddDevice)
      {
        reading.devices.push_back(Rules::StandingOf(_log, draft.event.id));
      }
    }

    const std::array<Crypto::Hash256, 3> devices{LAPTOP, PHONE, NODE};
    const std::array<std::uint32_t, 3> tags{LAPTOP_TAG, PHONE_TAG, NODE_TAG};
    for (std::size_t device = 0; device < devices.size(); ++device)
    {
      reading.heirs[device] = Rules::HeirOf(_log, devices[device]);
      for (std::uint64_t number = 1; number <= 3; ++number)
      {
        for (const std::vector<Crypto::Hash256>* cites : {&household, &_late})
        {
          Rules::SignedItem item;
          item.device = devices[device];
          item.link = LinkAt(tags[device], number);
          item.cites = *cites;
          item.keyCertifiedAt = *cites;
          reading.admissions.push_back(Rules::Admit(_log, ChainFor(devices[device]), item));
        }
      }
    }

    reading.decider = Rules::DecidingDevice(_log, LAPTOP, reading.isFrozen);
    const std::vector<Rules::OrderEntry> entries = Entries(_late);
    const std::vector<Rules::DeviceChain> chains{{LAPTOP, laptopChain}, {PHONE, phoneChain}, {NODE, nodeChain}};
    const Rules::OrderJudgment judgment = Rules::JudgeOrder(_log, LAPTOP, chains, entries);
    reading.entries = judgment.standings;
    CheckOrder(_log, entries, judgment, chains);
    return reading;
  }

  // The order of an object the laptop decides: three entries by the laptop, and entries by the phone and by the node
  // that only count where one of them is the heir.
  [[nodiscard]] std::vector<Rules::OrderEntry> Entries(const std::vector<Crypto::Hash256>& _late) const
  {
    struct Plan
    {
      std::uint32_t id;
      std::uint32_t follows;
      Crypto::Hash256 device;
      std::uint32_t tag;
      std::uint64_t number;
      bool isLate;
    };
    const std::array plans{
      Plan{501, 0, LAPTOP, LAPTOP_TAG, 1, false}, Plan{502, 501, LAPTOP, LAPTOP_TAG, 2, false}, Plan{503, 502, LAPTOP, LAPTOP_TAG, 3, true},
      Plan{511, 501, PHONE, PHONE_TAG, 1, true},  Plan{512, 511, PHONE, PHONE_TAG, 2, true},    Plan{513, 502, PHONE, PHONE_TAG, 3, true},
      Plan{521, 501, NODE, NODE_TAG, 1, true},    Plan{522, 511, NODE, NODE_TAG, 2, true},
    };
    std::vector<Rules::OrderEntry> entries;
    for (const Plan& plan : plans)
    {
      Rules::OrderEntry entry;
      entry.id = Id(plan.id);
      entry.follows = plan.follows == 0 ? Crypto::Hash256{} : Id(plan.follows);
      entry.item.device = plan.device;
      entry.item.link = LinkAt(plan.tag, plan.number);
      entry.item.cites = plan.isLate ? _late : household;
      entry.item.keyCertifiedAt = entry.item.cites;
      entries.push_back(entry);
    }
    return entries;
  }

  void CheckOrder(const Rules::JudgedLog& _log, const std::vector<Rules::OrderEntry>& _entries, const Rules::OrderJudgment& _judgment,
                  const std::vector<Rules::DeviceChain>& _chains)
  {
    // The devices that have decided this object, one after the other.
    std::vector<Crypto::Hash256> line{LAPTOP};
    for (;;)
    {
      const Rules::Heir heir = Rules::HeirOf(_log, line.back());
      if (!heir.isNamed || std::find(line.begin(), line.end(), heir.device) != line.end())
      {
        break;
      }
      line.push_back(heir.device);
    }

    std::size_t inOrderCount = 0;
    for (std::size_t index = 0; index < _entries.size(); ++index)
    {
      if (_judgment.standings[index] != Rules::EntryStanding::InOrder)
      {
        continue;
      }
      ++inOrderCount;
      const Rules::OrderEntry& entry = _entries[index];
      Expect(std::find(line.begin(), line.end(), entry.item.device) != line.end(),
             "an entry is in order by a device that never decided the object");
      Expect(Rules::Admit(_log, ChainFor(entry.item.device), entry.item) == Rules::Admission::Admitted,
             "an entry is in order although its item is not admitted");
      const Rules::Heir heir = Rules::HeirOf(_log, entry.item.device);
      if (heir.isNamed)
      {
        Expect(Rules::IsAtOrBelow(ChainFor(entry.item.device), entry.item.link, heir.start) == Rules::Below::Yes,
               "a decision above the heir's start is in order");
      }
      for (std::size_t other = 0; other < _entries.size(); ++other)
      {
        const bool isOtherInOrder = _judgment.standings[other] == Rules::EntryStanding::InOrder;
        Expect(other == index || !isOtherInOrder || _entries[other].follows != entry.follows, "two entries are in order at one place");
        if (_entries[other].id == entry.follows)
        {
          Expect(isOtherInOrder, "an entry is in order after one that is not");
        }
      }
    }
    Expect(_judgment.hasHead == (inOrderCount != 0), "the order has entries and no head, or a head and no entries");

    // The answer does not depend on the order the entries are handed over in.
    std::vector<Rules::OrderEntry> reversed(_entries.rbegin(), _entries.rend());
    const Rules::OrderJudgment again = Rules::JudgeOrder(_log, LAPTOP, _chains, reversed);
    const std::vector<Rules::EntryStanding> turned(again.standings.rbegin(), again.standings.rend());
    Expect(turned == _judgment.standings && again.hasHead == _judgment.hasHead && again.head == _judgment.head,
           "the order depends on how the entries were handed over");
  }

  // Rule 1: the answer is a function of the set of events, not of the order they arrived in.
  void CheckArrival(const Rules::JudgedLog& _log)
  {
    std::vector<Rules::KeyEvent> events = world.Events();
    for (int turn = 0; turn < 2; ++turn)
    {
      if (turn == 0)
      {
        std::reverse(events.begin(), events.end());
      }
      else
      {
        std::rotate(events.begin(), events.begin() + static_cast<std::ptrdiff_t>(events.size() / 2), events.end());
      }
      const Rules::JudgedLog again = Rules::JudgeLog(events, INCEPTION);
      Expect(again.standings == _log.standings && again.isContested == _log.isContested && again.rootKeys == _log.rootKeys &&
               again.fallbackCommitment == _log.fallbackCommitment,
             "the judgment depends on the order the events arrived in");
    }
  }

  // Rules 2, 3, 4 and 7, read off the result: what counts was signed with authority that counts and that it had seen,
  // and nothing counts that an event that counts voids.
  void CheckStructure(const Rules::JudgedLog& _log)
  {
    Expect(_log.fault == Rules::LogFault::None && _log.hasInception, "the log is refused");
    Expect(_log.rootKeys[0] != _log.rootKeys[1] && _log.rootKeys[0] != Crypto::Hash256{} && _log.rootKeys[1] != Crypto::Hash256{},
           "there are not exactly two root keys");
    const std::size_t count = _log.events.size();
    for (std::size_t index = 0; index < count; ++index)
    {
      if (_log.standings[index] == EventStanding::Kept)
      {
        Expect(_log.isContested &&
                 (_log.events[index].kind == KeyEventKind::Remove || _log.events[index].kind == KeyEventKind::ReplaceRootKey),
               "something other than a removal is kept, or without a contest");
      }
      if (_log.standings[index] != EventStanding::Counts)
      {
        continue;
      }
      const Rules::KeyEvent& event = _log.events[index];
      if (event.kind == KeyEventKind::Suspend)
      {
        const std::size_t added = Rules::FindEvent(_log, event.signer);
        Expect(added != Rules::NO_EVENT && _log.standings[added] == EventStanding::Counts && Rules::HasSeen(_log, index, added),
               "a suspension counts that no device of yours signed");
        Expect(added == Rules::NO_EVENT || _log.events[added].isInteractive, "a suspension counts that a headless device signed");
      }
      else if (event.kind == KeyEventKind::Switch)
      {
        // A switch stands on the fallback key (ADR-149): on the event that committed to it, which counts and which it
        // rests on. The key that signed beside it was a root key in what the switch rests on, and whether the event
        // that made it one still counts is not asked: CheckASwitchStands judges that past.
        bool hasCommitment = false;
        bool hasMaker = false;
        for (std::size_t source = 0; source < count; ++source)
        {
          const Rules::KeyEvent& from = _log.events[source];
          const bool commits = (from.kind == KeyEventKind::Inception || from.kind == KeyEventKind::Switch) && source != index &&
                               from.fallbackCommitment == event.fallbackKey;
          hasCommitment =
            hasCommitment || (commits && _log.standings[source] == EventStanding::Counts && Rules::HasSeen(_log, index, source));
          const bool makesRootKey = ((from.kind == KeyEventKind::Inception || from.kind == KeyEventKind::Switch) &&
                                     (from.rootKeys[0] == event.signer || from.rootKeys[1] == event.signer)) ||
                                    (from.kind == KeyEventKind::ReplaceRootKey && from.addedKey == event.signer);
          hasMaker = hasMaker || (makesRootKey && source != index && Rules::HasSeen(_log, index, source));
        }
        Expect(hasCommitment, "a switch counts whose fallback key no event that counts committed to");
        Expect(hasMaker, "a switch counts that no key signed that was ever made a root key");
      }
      else if (event.kind != KeyEventKind::Inception)
      {
        bool hasAuthority = false;
        for (std::size_t source = 0; source < count; ++source)
        {
          const Rules::KeyEvent& from = _log.events[source];
          const bool makesRootKey = ((from.kind == KeyEventKind::Inception || from.kind == KeyEventKind::Switch) &&
                                     (from.rootKeys[0] == event.signer || from.rootKeys[1] == event.signer)) ||
                                    (from.kind == KeyEventKind::ReplaceRootKey && from.addedKey == event.signer);
          hasAuthority =
            hasAuthority || (makesRootKey && _log.standings[source] == EventStanding::Counts && Rules::HasSeen(_log, index, source));
        }
        Expect(hasAuthority, "an event counts that no root key signed");
      }

      for (std::size_t other = 0; other < count; ++other)
      {
        if (other == index || _log.standings[other] != EventStanding::Counts)
        {
          continue;
        }
        const Rules::KeyEvent& against = _log.events[other];
        const bool hadSeen = Rules::HasSeen(_log, index, other);
        const bool areApart = !hadSeen && !Rules::HasSeen(_log, other, index);
        if (event.kind == KeyEventKind::ReplaceRootKey && RestsOnRootAuthority(against.kind) && against.kind != KeyEventKind::Switch &&
            against.signer == event.subject)
        {
          // Unless a switch that had seen the removal named the key again, and the event had seen that switch.
          bool isGivenBack = false;
          for (std::size_t later = 0; later < count; ++later)
          {
            const Rules::KeyEvent& from = _log.events[later];
            isGivenBack = isGivenBack || (from.kind == KeyEventKind::Switch && _log.standings[later] == EventStanding::Counts &&
                                          (from.rootKeys[0] == against.signer || from.rootKeys[1] == against.signer) &&
                                          Rules::HasSeen(_log, later, index) && Rules::HasSeen(_log, other, later));
          }
          Expect(hadSeen || isGivenBack, "an event counts that a removed root key signed and its removal had not seen");
        }
        if (event.kind == KeyEventKind::Remove && against.kind == KeyEventKind::Suspend && against.signer == event.subject)
        {
          Expect(hadSeen, "an event counts that a removed device signed and its removal had not seen");
        }
        if (event.kind == KeyEventKind::Suspend && against.kind == KeyEventKind::Remove && against.subject == event.signer)
        {
          Expect(!hadSeen, "a suspension counts that a device signed after it had seen its own removal");
        }
        if (event.kind == KeyEventKind::Switch && RestsOnRootAuthority(against.kind))
        {
          Expect(!areApart, "an event counts that a switch had not seen");
        }
        if (event.kind == KeyEventKind::ReplaceRootKey && against.kind == KeyEventKind::ReplaceRootKey)
        {
          Expect(!areApart, "two replacements of a root key count that had not seen each other");
        }
      }
    }
  }

  // The other half: what must happen. Every check above is passed by rules that let nothing count, so here an event
  // that had seen everything, and that the log before it gives every right to, has to count. A switch with the
  // committed fallback key and a root key counts even while contested, which is what ends a contest.
  void CheckItTakesEffect(const Rules::JudgedLog& _before, const Rules::JudgedLog& _after, const Rules::KeyEvent& _last)
  {
    if (pasts.back() + 1 != 1u << AddedCount() || hasSeenHousehold.back() == 0 || RESTS_ON_EVERY_MAKER)
    {
      return;
    }
    const bool isRootKey = _last.signer == _before.rootKeys[0] || _last.signer == _before.rootKeys[1];
    const Rules::DeviceStanding subject = Rules::StandingOf(_before, _last.subject);
    bool isDue = false;
    switch (_last.kind)
    {
    case KeyEventKind::AddDevice:
    case KeyEventKind::LowerTimeFloor:
      isDue = isRootKey && !_before.isContested;
      break;
    case KeyEventKind::Remove:
      isDue = isRootKey && !_before.isContested && subject.isYours && !_last.namesHeir;
      break;
    case KeyEventKind::Lift:
    case KeyEventKind::AcceptHeld:
      isDue = isRootKey && !_before.isContested && subject.isYours;
      break;
    case KeyEventKind::Switch:
      isDue = isRootKey && _last.fallbackKey == _before.fallbackCommitment;
      break;
    case KeyEventKind::Suspend:
    {
      const Rules::DeviceStanding signer = Rules::StandingOf(_before, _last.signer);
      isDue = signer.isYours && !signer.isRemoved && signer.isInteractive && subject.isYours;
      break;
    }
    case KeyEventKind::Inception:
    case KeyEventKind::NameHeir:
    case KeyEventKind::ReplaceRootKey:
    case KeyEventKind::StateAlgorithms:
    case KeyEventKind::RotateRecoveryKey:
      break;
    }
    if (isDue)
    {
      Expect(StandingOfEvent(_after, _last.id) == EventStanding::Counts, "an event with every right to count does not");
    }
    if (_last.kind == KeyEventKind::Switch && isDue)
    {
      Expect(_after.rootKeys == _last.rootKeys, "a switch counts and the root keys are not the ones it names");
    }
    if (_last.kind == KeyEventKind::Remove && isDue)
    {
      Expect(Rules::StandingOf(_after, _last.subject).isRemoved, "a removal counts and the device is not removed");
    }
    if (_last.kind == KeyEventKind::Suspend && isDue)
    {
      Expect(Rules::StandingOf(_after, _last.subject).isSuspended, "a suspension counts and the device is not suspended");
    }
    if (_last.kind == KeyEventKind::Lift && isDue)
    {
      Expect(!Rules::StandingOf(_after, _last.subject).isSuspended,
             "a lift that reaches every suspension counts and the device is suspended");
    }
  }

  [[nodiscard]] static Rules::JudgedLog JudgeHeld(const std::vector<Rules::KeyEvent>& _all, std::uint32_t _held)
  {
    std::vector<Rules::KeyEvent> events;
    for (std::size_t place = 0; place < _all.size(); ++place)
    {
      if ((_held >> place & 1u) != 0)
      {
        events.push_back(_all[place]);
      }
    }
    return Rules::JudgeLog(events, INCEPTION);
  }

  // What a holder is left with: it judges what it holds and drops what the judgment says can be left out, until
  // nothing can. An event that waits for what it rests on is kept waiting.
  [[nodiscard]] static std::uint32_t Drop(const std::vector<Rules::KeyEvent>& _all, std::uint32_t _held)
  {
    for (;;)
    {
      const Rules::JudgedLog judged = JudgeHeld(_all, _held);
      std::uint32_t kept = _held;
      for (std::size_t place = 0; place < _all.size(); ++place)
      {
        const std::size_t index = Rules::FindEvent(judged, _all[place].id);
        if (index != Rules::NO_EVENT && judged.isSpent[index] != 0)
        {
          kept &= ~(1u << place);
        }
      }
      if (kept == _held)
      {
        return _held;
      }
      _held = kept;
    }
  }

  // The events of `_held` that are judged: not the ones that wait.
  [[nodiscard]] static std::uint32_t Judged(const std::vector<Rules::KeyEvent>& _all, std::uint32_t _held)
  {
    const Rules::JudgedLog judged = JudgeHeld(_all, _held);
    for (std::size_t place = 0; place < _all.size(); ++place)
    {
      const std::size_t index = Rules::FindEvent(judged, _all[place].id);
      if (index != Rules::NO_EVENT && judged.standings[index] == EventStanding::Incomplete)
      {
        _held &= ~(1u << place);
      }
    }
    return _held;
  }

  // A holder that is offered the events in this order, again and again. It takes each one, and drops what can then be
  // left out, the new one among them. An event that waits may be taken and dropped for ever, when what it waits for is
  // itself dropped; so the holder is at rest when a whole round of offers ends as the round before it ended, and the
  // judged events it then holds are the answer. NEVER when it does not come to rest.
  static constexpr std::uint32_t NEVER = UINT32_MAX;
  [[nodiscard]] static std::uint32_t Settle(const std::vector<Rules::KeyEvent>& _all, const std::vector<std::size_t>& _order)
  {
    std::uint32_t held = 0;
    std::uint32_t heldBefore = NEVER;
    for (int round = 0; round < 12; ++round)
    {
      for (const std::size_t place : _order)
      {
        if ((held >> place & 1u) == 0)
        {
          held = Drop(_all, held | 1u << place);
        }
      }
      if (held == heldBefore)
      {
        return Judged(_all, held);
      }
      heldBefore = held;
    }
    return NEVER;
  }

  // The holder as it is built. It is offered each event as it arrives. What it has judged and dropped it remembers,
  // and is not offered again until it newly takes an event a root key signed: a suspension brings nothing back, and
  // if each one of a flood set off a round of offers the work would grow with the square of the flood. And when an
  // event it is offered has to wait, it asks once more for what that event rests on, remembered or not: an event
  // that was dropped stays when something that stays rests on it.
  struct Holder
  {
    const std::vector<Rules::KeyEvent>& all;
    std::uint32_t held = 0;
    std::uint32_t remembered = 0;
    bool hasTakenRootEvent = false;
    // A holder with a shelf (ADR-148) keeps what it dropped of the events that a root key signed and that it had judged
    // before, and offers those to itself again whenever it newly takes an event a root key signed.
    bool hasShelf = false;
    std::uint32_t counted = 0;
    bool isOfferingShelf = false;

    [[nodiscard]] std::uint32_t PlaceOf(const Crypto::Hash256& _id) const noexcept
    {
      std::uint32_t place = 0;
      while (place < all.size() && all[place].id != _id)
      {
        ++place;
      }
      return place;
    }

    void Offer(std::size_t _place, bool _isAskedFor)
    {
      const std::uint32_t bit = 1u << _place;
      if ((held & bit) != 0 || ((remembered & bit) != 0 && !_isAskedFor))
      {
        return;
      }
      const std::uint32_t before = held | bit;
      held = Drop(all, before);
      remembered |= before & ~held;
      const std::uint32_t judged = Judged(all, held);
      counted |= judged;
      const Rules::KeyEvent& event = all[_place];
      if ((judged & bit) != 0)
      {
        hasTakenRootEvent = hasTakenRootEvent || event.kind != KeyEventKind::Suspend;
        if (hasShelf && event.kind != KeyEventKind::Suspend && !isOfferingShelf)
        {
          // Until a round of the shelf takes nothing more: one that comes back may be what another rests on.
          isOfferingShelf = true;
          for (std::uint32_t heldBefore = held + 1; heldBefore != held;)
          {
            heldBefore = held;
            for (std::size_t place = 0; place < all.size(); ++place)
            {
              const std::uint32_t shelved = remembered & counted & ~held;
              if ((shelved >> place & 1u) != 0 && all[place].kind != KeyEventKind::Suspend)
              {
                Offer(place, true);
              }
            }
          }
          isOfferingShelf = false;
        }
      }
      else if ((held & bit) != 0 && !_isAskedFor)
      {
        // It waits. A suspension rests on the two devices it names.
        const std::array<Crypto::Hash256, 2> devices{event.signer, event.subject};
        const std::span<const Crypto::Hash256> rests =
          event.kind == KeyEventKind::Suspend ? std::span<const Crypto::Hash256>(devices) : event.restsOn;
        for (const Crypto::Hash256& rested : rests)
        {
          const std::uint32_t place = PlaceOf(rested);
          if (place < all.size())
          {
            Offer(place, true);
          }
        }
      }
    }
  };

  [[nodiscard]] static std::uint32_t SettleOnRootEvents(const std::vector<Rules::KeyEvent>& _all, const std::vector<std::size_t>& _order,
                                                        bool _hasShelf = false)
  {
    Holder holder{_all};
    holder.hasShelf = _hasShelf;
    for (int round = 0; round < 12; ++round)
    {
      holder.hasTakenRootEvent = false;
      for (const std::size_t place : _order)
      {
        holder.Offer(place, false);
      }
      if (!holder.hasTakenRootEvent)
      {
        return Judged(_all, holder.held);
      }
      holder.remembered = 0;
    }
    return NEVER;
  }

  // ADR-033: holders that were offered the same events end with the same events, whatever the order, and what they
  // end with says the same about every device as the whole log does.
  void CheckHolders(const Rules::JudgedLog& _log)
  {
    const std::vector<Rules::KeyEvent> all = world.Events();
    std::vector<std::size_t> order(all.size());
    for (std::size_t place = 0; place < order.size(); ++place)
    {
      order[place] = place;
    }
    const std::uint32_t first = Settle(all, order);
    Expect(first == SettleOnRootEvents(all, order), "a holder that is offered again only after root-key events ends with other events");
    std::reverse(order.begin(), order.end());
    const std::uint32_t second = Settle(all, order);
    Expect(second == SettleOnRootEvents(all, order), "a holder that is offered again only after root-key events ends with other events");
    std::rotate(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(order.size() / 2), order.end());
    const std::uint32_t third = Settle(all, order);
    Expect(third == SettleOnRootEvents(all, order), "a holder that is offered again only after root-key events ends with other events");
    Expect(first != NEVER && second != NEVER && third != NEVER, "a holder that drops what can be left out never comes to rest");
    // ADR-148: a holder that keeps what it dropped, and offers that to itself, ends where the others end.
    Expect(third == SettleOnRootEvents(all, order, true), "a holder with a shelf ends with other events");
    std::rotate(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(order.size() - order.size() / 2), order.end());
    Expect(second == SettleOnRootEvents(all, order, true), "a holder with a shelf ends with other events");
    std::reverse(order.begin(), order.end());
    Expect(first == SettleOnRootEvents(all, order, true), "a holder with a shelf ends with other events");
    Expect(first == second && first == third, "two holders that were offered the same events end with different ones");
    Expect(first == Judged(all, Drop(all, (1u << all.size()) - 1u)), "a holder that is offered everything at once ends with other events");
    if (first == NEVER)
    {
      return;
    }

    std::vector<Rules::KeyEvent> held;
    for (std::size_t place = 0; place < all.size(); ++place)
    {
      if ((first >> place & 1u) != 0)
      {
        held.push_back(all[place]);
      }
    }
    const Rules::JudgedLog left = Rules::JudgeLog(held, INCEPTION);
    Expect(left.isContested == _log.isContested && left.rootKeys == _log.rootKeys && left.fallbackCommitment == _log.fallbackCommitment &&
             Rules::LoweredTimeFloor(left) == Rules::LoweredTimeFloor(_log) && Rules::MemberCount(left) == Rules::MemberCount(_log),
           "what a holder is left with says something else about the identity than the whole log");
    for (const Crypto::Hash256& device : {LAPTOP, PHONE, NODE})
    {
      const Rules::DeviceStanding whole = Rules::StandingOf(_log, device);
      const Rules::DeviceStanding kept = Rules::StandingOf(left, device);
      Expect(whole.isYours == kept.isYours && whole.isRemoved == kept.isRemoved && whole.isSuspended == kept.isSuspended,
             "what a holder is left with says something else about a device than the whole log");
      const Rules::Heir wholeHeir = Rules::HeirOf(_log, device);
      const Rules::Heir keptHeir = Rules::HeirOf(left, device);
      Expect(wholeHeir.isNamed == keptHeir.isNamed && wholeHeir.device == keptHeir.device &&
               wholeHeir.start.number == keptHeir.start.number,
             "what a holder is left with names another heir than the whole log");
    }
  }

  // And for work: what a device of yours signed is admitted, and what the laptop decided is in order, as long as no
  // event in the log is aimed at that device at all.
  void CheckUntouchedWorkStands(const Rules::JudgedLog& _log, const Reading& _reading)
  {
    const std::array<Crypto::Hash256, 3> devices{LAPTOP, PHONE, NODE};
    for (std::size_t device = 0; device < devices.size(); ++device)
    {
      bool isAimedAt = false;
      for (const Draft& draft : world.drafts)
      {
        isAimedAt = isAimedAt || ((draft.event.kind == KeyEventKind::Suspend || draft.event.kind == KeyEventKind::Remove) &&
                                  draft.event.subject == devices[device]);
      }
      if (isAimedAt || !Rules::StandingOf(_log, devices[device]).isYours)
      {
        continue;
      }
      // Six readings for each device: its items 1 to 3, each citing the household and then the late position.
      for (std::size_t number = 0; number < 3; ++number)
      {
        Expect(_reading.admissions[device * 6 + number * 2] == Rules::Admission::Admitted, "work of an untouched device is not admitted");
      }
      if (device == 0)
      {
        Expect(_reading.entries[0] == Rules::EntryStanding::InOrder && _reading.entries[1] == Rules::EntryStanding::InOrder,
               "what an untouched deciding device decided is not in order");
      }
    }
  }

  // ADR-149: a switch stands on the fallback key, and only another switch takes it away.
  void CheckASwitchStands(const Rules::JudgedLog& _before, const Rules::JudgedLog& _after, const Rules::KeyEvent& _last)
  {
    if (_last.kind != KeyEventKind::Switch)
    {
      // Whoever signed this had no fallback key. Whatever they say they had seen, no switch counts or is void because
      // of it.
      bool isSwitchedBefore = false;
      for (std::size_t index = 0; index < _before.events.size(); ++index)
      {
        if (_before.events[index].kind != KeyEventKind::Switch)
        {
          continue;
        }
        Expect(StandingOfEvent(_after, _before.events[index].id) == _before.standings[index],
               "an event without the fallback key changed the standing of a switch");
        isSwitchedBefore = isSwitchedBefore || (_before.standings[index] == EventStanding::Counts && !_before.isContested &&
                                                _before.events[index].rootKeys == _before.rootKeys);
      }
      // And after a switch whose root keys are still the root keys, a key that is not one of them changes nothing at
      // all: it does not contest the identity either. That is what ends a key for good.
      const bool isSignedByRootKey = _last.signer == _before.rootKeys[0] || _last.signer == _before.rootKeys[1];
      if (isSwitchedBefore && !isSignedByRootKey && !RESTS_ON_EVERY_MAKER)
      {
        bool isUnchanged = !_after.isContested && _after.rootKeys == _before.rootKeys &&
                           StandingOfEvent(_after, _last.id) != EventStanding::Counts &&
                           StandingOfEvent(_after, _last.id) != EventStanding::Kept;
        for (std::size_t index = 0; index < _before.events.size(); ++index)
        {
          isUnchanged = isUnchanged && StandingOfEvent(_after, _before.events[index].id) == _before.standings[index];
        }
        Expect(isUnchanged, "a key that a switch ended changed something");
      }
      return;
    }

    // The switch itself. It counts in the log of what it rests on, and the whole log holds no other switch than those
    // it rests on: then it counts, whatever the root keys have signed and whatever of that it names.
    const std::vector<Rules::KeyEvent> all = world.Events();
    std::vector<std::uint8_t> isRested(all.size(), 0);
    isRested.back() = 1;
    for (std::size_t place = all.size(); place-- > 0;)
    {
      if (isRested[place] == 0)
      {
        continue;
      }
      for (const Crypto::Hash256& name : world.drafts[place].restsOn)
      {
        for (std::size_t below = 0; below < place; ++below)
        {
          isRested[below] = isRested[below] != 0 || all[below].id == name ? 1 : 0;
        }
      }
    }
    std::vector<Rules::KeyEvent> rested;
    bool hasOtherSwitch = false;
    for (std::size_t place = 0; place < all.size(); ++place)
    {
      if (isRested[place] != 0)
      {
        rested.push_back(all[place]);
      }
      else
      {
        hasOtherSwitch = hasOtherSwitch || all[place].kind == KeyEventKind::Switch;
      }
    }
    const bool countsInItsPast = StandingOfEvent(Rules::JudgeLog(rested, INCEPTION), _last.id) == EventStanding::Counts;
    if (countsInItsPast && !hasOtherSwitch)
    {
      Expect(StandingOfEvent(_after, _last.id) == EventStanding::Counts,
             "a switch with the fallback key and a root key of what it rests on does not count");
      Expect(_after.rootKeys == _last.rootKeys && _after.fallbackCommitment == _last.fallbackCommitment,
             "a switch counts and the root keys or the commitment are not the ones it names");
    }
    if (!countsInItsPast)
    {
      Expect(StandingOfEvent(_after, _last.id) != EventStanding::Counts, "a switch counts that does not count in what it rests on");
    }
  }

  // What the last event may and may not have done, against the same log without it.
  void CheckLastEvent(const Rules::JudgedLog& _before, const Rules::JudgedLog& _after)
  {
    const Rules::KeyEvent& last = world.drafts.back().event;
    std::vector<Crypto::Hash256> late = household;
    for (std::size_t slot = 0; slot + 1 < AddedCount(); ++slot)
    {
      late.push_back(AddedId(slot));
    }
    const Reading before = Read(_before, late);
    const Reading after = Read(_after, late);

    bool areOthersUnchanged = _before.isContested == _after.isContested && _before.rootKeys == _after.rootKeys;
    for (std::size_t index = 0; index < _before.events.size(); ++index)
    {
      areOthersUnchanged = areOthersUnchanged && StandingOfEvent(_after, _before.events[index].id) == _before.standings[index];
    }

    if (last.kind == KeyEventKind::Suspend)
    {
      // One device cannot give itself or anything else more than it had: it can only take away, and only what a
      // suspension takes.
      Expect(areOthersUnchanged, "a device-signed event changed the standing of another event");
      for (std::size_t device = 0; device < before.devices.size(); ++device)
      {
        Expect(before.devices[device].isYours == after.devices[device].isYours &&
                 before.devices[device].isRemoved == after.devices[device].isRemoved &&
                 (!before.devices[device].isSuspended || after.devices[device].isSuspended),
               "a device-signed event added, removed or resumed a device");
      }
      for (std::size_t item = 0; item < before.admissions.size(); ++item)
      {
        Expect(after.admissions[item] != Rules::Admission::Admitted || before.admissions[item] == Rules::Admission::Admitted,
               "a device-signed event admitted work that was not admitted");
      }
      for (std::size_t entry = 0; entry < before.entries.size(); ++entry)
      {
        Expect(after.entries[entry] != Rules::EntryStanding::InOrder || before.entries[entry] == Rules::EntryStanding::InOrder,
               "a device-signed event put an entry in order");
      }
      for (std::size_t device = 0; device < before.heirs.size(); ++device)
      {
        Expect(before.heirs[device].isNamed == after.heirs[device].isNamed && before.heirs[device].device == after.heirs[device].device,
               "a device-signed event changed an heir");
      }
      Expect(before.decider == after.decider && before.isFrozen == after.isFrozen, "a device-signed event changed who decides");

      if (Rules::StandingOf(_before, last.signer).isRemoved)
      {
        // Rule 3 and its reason: a device that has been removed changes nothing at all, whatever it claims to have seen.
        Expect(StandingOfEvent(_after, last.id) != EventStanding::Counts, "an event by a removed device counts");
        Expect(before.admissions == after.admissions && before.entries == after.entries,
               "an event by a removed device changed what is admitted");
        for (std::size_t device = 0; device < before.devices.size(); ++device)
        {
          Expect(before.devices[device].isSuspended == after.devices[device].isSuspended, "a removed device suspended a device");
        }
      }
      return;
    }

    if (last.kind == KeyEventKind::Switch && StandingOfEvent(_after, last.id) == EventStanding::Counts &&
        pasts.back() + 1 == 1u << AddedCount() && hasSeenHousehold.back() != 0)
    {
      // Rule 6: contested until the fallback key is used. A switch that had seen everything ends every contest.
      Expect(!_after.isContested, "the identity is contested after a switch that had seen everything");
    }

    CheckItTakesEffect(_before, _after, last);
    CheckUntouchedWorkStands(_after, after);
    CheckASwitchStands(_before, _after, last);

    const bool isSignedByRootKey = last.signer == _before.rootKeys[0] || last.signer == _before.rootKeys[1];
    if (last.kind != KeyEventKind::Switch && !isSignedByRootKey)
    {
      // A key that is not a root key, a removed root key among them, makes no device yours. It can still contest the
      // identity by back-dating a removal of the other key: ADR-032 reports that, and what follows from it.
      for (std::size_t device = 0; device < before.devices.size(); ++device)
      {
        Expect(!after.devices[device].isYours || before.devices[device].isYours, "a key that is not a root key made a device yours");
      }
      Expect(!Rules::StandingOf(_after, last.id).isYours, "a key that is not a root key added a device");
      if (!_after.isContested)
      {
        Expect(areOthersUnchanged && before.admissions == after.admissions && before.entries == after.entries,
               "a key that is not a root key changed something without contesting the identity");
      }
    }
  }

  void Explore(const Rules::JudgedLog& _parent)
  {
    const std::size_t slot = AddedCount();
    const std::uint32_t maskCount = 1u << slot;
    for (const MenuItem& item : slot == 0 ? firstOf : menu)
    {
      for (std::uint32_t mask = 0; mask < maskCount; ++mask)
      {
        for (const bool seesHousehold : {true, false})
        {
          // What an event named is closed under nothing: it may name an event and not what that event named.
          std::vector<Crypto::Hash256> named{INCEPTION};
          if (seesHousehold)
          {
            named.insert(named.end(), {LAPTOP, PHONE, NODE});
          }
          for (std::size_t other = 0; other < slot; ++other)
          {
            if ((mask >> other & 1u) != 0)
            {
              named.push_back(AddedId(other));
            }
          }
          world.AddNaming(item.make(AddedId(slot)), named);
          pasts.push_back(mask | 1u << slot);
          hasSeenHousehold.push_back(seesHousehold ? 1 : 0);
          names.push_back(item.name);

          const Rules::JudgedLog judged = world.Judge();
          ++logCount;
          CheckArrival(judged);
          CheckStructure(judged);
          CheckLastEvent(_parent, judged);
          if (slot < holdersDepth)
          {
            CheckHolders(judged);
          }
          if (failure.empty() && slot + 1 < depth)
          {
            Explore(judged);
          }

          world.drafts.pop_back();
          pasts.pop_back();
          hasSeenHousehold.pop_back();
          names.pop_back();
          if (!failure.empty())
          {
            return;
          }
        }
      }
    }
  }
};

// Every log whose first added event is one of _firstOf and whose others are any of _menu.
void Run(std::span<const MenuItem> _menu, std::span<const MenuItem> _firstOf, std::size_t _depth, std::size_t _holdersDepth)
{
  for (const bool isLaterHashLower : {false, true})
  {
    Explorer explorer;
    explorer.menu = _menu;
    explorer.firstOf = _firstOf;
    explorer.depth = _depth;
    explorer.holdersDepth = _holdersDepth;
    explorer.isLaterHashLower = isLaterHashLower;
    explorer.world.restsOnEveryMaker = RESTS_ON_EVERY_MAKER;
    explorer.Explore(explorer.world.Judge());
    const std::string summary = std::to_string(explorer.logCount) + " logs judged at depth " + std::to_string(_depth) +
                                (isLaterHashLower ? ", a later event having the lower hash" : ", a later event having the higher hash");
    Logger::WriteMessage(summary.c_str());
    if (!explorer.failure.empty())
    {
      Logger::WriteMessage(explorer.failure.c_str());
      Assert::Fail(L"The rules broke an invariant: the ordering is in the test's output.");
    }
  }
}

} // namespace

TEST_CLASS(LogHarnessTests)
{
public:
  TEST_METHOD(EveryOrderingOfDeviceEvents)
  {
    Run(DEVICE_MENU, DEVICE_MENU, LOG_HARNESS_DEPTH, HOLDERS_DEPTH);
  }

  TEST_METHOD(EveryOrderingOfRootKeyEvents)
  {
    Run(ROOT_MENU, ROOT_MENU, LOG_HARNESS_DEPTH, HOLDERS_DEPTH);
  }

  // The holders cost too much to be checked at the last event of the two menus above, and three replacements are what it
  // takes for each to be void beside the next (ADR-151). This menu is small enough to check them at every depth. It is one
  // test for each first event, because all of them in one took over an hour under the address sanitizer (ADR-150).
  TEST_METHOD(EveryOrderingOfReplacementsAfterKey1ReplacesKey2ByKey3)
  {
    RunReplacementsAfter<0>();
  }

  TEST_METHOD(EveryOrderingOfReplacementsAfterKey1ReplacesKey2ByKey5)
  {
    RunReplacementsAfter<1>();
  }

  TEST_METHOD(EveryOrderingOfReplacementsAfterKey2ReplacesKey1ByKey4)
  {
    RunReplacementsAfter<2>();
  }

  TEST_METHOD(EveryOrderingOfReplacementsAfterKey3ReplacesKey1ByKey4)
  {
    RunReplacementsAfter<3>();
  }

  TEST_METHOD(EveryOrderingOfReplacementsAfterKey3AddsADevice)
  {
    RunReplacementsAfter<4>();
  }

  TEST_METHOD(EveryOrderingOfReplacementsAfterKey5AddsADevice)
  {
    RunReplacementsAfter<5>();
  }

private:
  template <std::size_t FIRST> static void RunReplacementsAfter()
  {
    static_assert(REPLACEMENT_MENU.size() == 6, "every event of the menu needs a test that begins with it");
    Run(REPLACEMENT_MENU, std::span<const MenuItem>(REPLACEMENT_MENU).subspan(FIRST, 1), REPLACEMENT_DEPTH, REPLACEMENT_DEPTH);
  }
};

} // namespace Neuron::RulesTests
