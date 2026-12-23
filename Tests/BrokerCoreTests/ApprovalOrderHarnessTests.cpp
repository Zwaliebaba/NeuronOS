// Tests/BrokerCoreTests/ApprovalOrderHarnessTests.cpp
//
// The rule that says whether a withdrawal ends an approval (ADR-086), run against every history up to a depth. A history
// is a row of steps from a menu: the center, which decides the task, gives; the center or the laptop takes back; one
// hands the other all it holds; a device starts again with its clock set wrong; the laptop's store is put back to empty,
// so that it takes back without knowing what it took back before, as a thief with a copy of its key would; the laptop is
// removed. The harness itself knows what happened in which order, which no device does, and holds every device against
// that after each step. At the end of a history a device that took no part is given every subset of what was made, in
// two orders and at two times of day. One run gives every device a room for two withdrawals.
//
// What has to hold:
//   - Nothing is released by something that was given without knowledge of a withdrawal the device holds. Knowledge is
//     what the harness saw arrive at the center before it gave, and never a date.
//   - What was given in knowledge of every withdrawal a device holds does release, when the device holds what it names.
//   - A device whose room is full releases nothing, at once and after a start.
//   - The same items give the same answer in either order.
// A failure prints the history.
#include "pch.h"
#include "BrokerCore/Authority.h"
#include "BrokerCore/CredentialBook.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

// How many steps a history has. The build server runs unoptimized code, where a signature takes milliseconds, and tens of
// them under the address sanitizer. So it runs depth 3 on every change, and depth 2 under the sanitizer. A deeper run is
// made by hand with NEURON_APPROVAL_HARNESS_DEPTH defined, and ADR-086 gives the figures of the last one.
#if defined(NEURON_APPROVAL_HARNESS_DEPTH)
constexpr std::size_t HARNESS_DEPTH = NEURON_APPROVAL_HARNESS_DEPTH;
#elif defined(__SANITIZE_ADDRESS__)
constexpr std::size_t HARNESS_DEPTH = 2;
#else
constexpr std::size_t HARNESS_DEPTH = 3;
#endif

using Encoding::RecordVerdict;

/// The clocks a device is started with. The center's stays within what its certificate allows, so that what it gives can
/// count. The laptop only takes back, so its clock may be years off.
constexpr std::uint64_t CENTER_AHEAD = WALL_START + 3 * DAY;
constexpr std::uint64_t LAPTOP_BEHIND = WALL_START - 400 * DAY;
constexpr std::uint64_t LAPTOP_AHEAD = WALL_START + 400 * DAY;
/// When the device that took no part looks: now, and once everything the center dated ahead has come into time.
constexpr std::array<std::uint64_t, 2> LOOKS{WALL_START, WALL_START + 4 * DAY};

enum class Step : std::uint8_t
{
  Give,                 // the center approves, or decides to host
  Renew,                // the center renews its latest decision. Only where decisions are made
  CenterTakes,          // the center takes back
  LaptopTakes,          // the laptop takes back
  LaptopTakesElsewhere, // the laptop takes back something else, which takes room and ends nothing here
  LaptopToCenter,       // the center is handed all the laptop holds
  CenterToLaptop,
  LaptopStartsBehind,
  LaptopStartsAhead,
  LaptopPutBack,     // the laptop's store is empty again: what it made is still held elsewhere
  CenterStartsAhead, // and back to the right time when it is ahead already
  LaptopRemoved,     // every device hears of it at once. Only where approvals are made
};

[[nodiscard]] const wchar_t* NameOf(Step _step)
{
  switch (_step)
  {
  case Step::Give:
    return L"center gives";
  case Step::Renew:
    return L"center renews";
  case Step::CenterTakes:
    return L"center takes back";
  case Step::LaptopTakes:
    return L"laptop takes back";
  case Step::LaptopTakesElsewhere:
    return L"laptop takes back elsewhere";
  case Step::LaptopToCenter:
    return L"laptop to center";
  case Step::CenterToLaptop:
    return L"center to laptop";
  case Step::LaptopStartsBehind:
    return L"laptop starts, clock behind";
  case Step::LaptopStartsAhead:
    return L"laptop starts, clock ahead";
  case Step::LaptopPutBack:
    return L"laptop's store put back";
  case Step::CenterStartsAhead:
    return L"center starts, clock changed";
  case Step::LaptopRemoved:
    return L"laptop removed";
  }
  return L"?";
}

/// What a history is about: whether a task is sensitive, or whether a device hosts an object.
enum class Subject : std::uint8_t
{
  Sensitivity,
  Hosting,
};

/// A set of what was made in a history, by its place in the row.
using Set = std::uint64_t;
[[nodiscard]] constexpr Set Only(std::size_t _index)
{
  return Set{1} << _index;
}
[[nodiscard]] constexpr bool Has(Set _set, std::size_t _index)
{
  return (_set >> _index) % 2 == 1;
}

/// Something that was made in a history, with what the harness knows of how it came about.
struct Made
{
  Credential item;
  Hash256 name{};
  bool isWithdrawal = false;
  bool isElsewhere = false;    // a withdrawal about another matter
  std::size_t device = CENTER; // who signed it
  std::uint64_t dated = 0;     // what gives: by its device's clock
  // A withdrawal: those of its device that it replaces, and all that its device knew of through them.
  Set replaces = 0;
  Set standsFor = 0;
  // What gives: the withdrawals that had reached the center when it was made, with all they stand for, those of them
  // that it had to name, and whether the laptop's removal had reached it.
  Set knows = 0;
  Set names = 0;
  bool knowsRemoval = false;
  std::size_t first = 0; // the decision a renewal goes back to, or itself
};

/// One device: its log and clock, the book it would have after a start, and what its store holds.
class Seat
{
public:
  Seat(const Household& _house, std::size_t _self, std::size_t _room)
    : books(_house, _self),
      room(_room)
  {
    Open();
  }

  void Open()
  {
    BrokerCore::LocalIdentity& identity = *books.identity;
    book = std::make_unique<BrokerCore::CredentialBook>(identity.log);
    book->Limit({.withdrawalsPerDeviceMax = room});
    rules =
      std::make_unique<BrokerCore::Authority>(identity.log, *book, identity.creations, identity.chains, identity.clock, identity.orders);
  }

  [[nodiscard]] bool Holds(std::size_t _made) const
  {
    return std::ranges::contains(held, _made);
  }

  /// False when the book answers something no item of a history may meet. A withdrawal may find the room full: the
  /// device has heard of it all the same, and the harness holds it to that.
  [[nodiscard]] bool Take(const std::vector<Made>& _made, std::size_t _index)
  {
    if (Holds(_index))
    {
      return true;
    }
    held.push_back(_index);
    return IsAsItShould(_made[_index], Offer(_made[_index]));
  }
  [[nodiscard]] RecordVerdict Offer(const Made& _made) const
  {
    return book->Take(Household::Together({_made.item})).verdicts.front();
  }
  [[nodiscard]] static bool IsAsItShould(const Made& _made, RecordVerdict _verdict)
  {
    return _verdict == RecordVerdict::Taken || (_made.isWithdrawal && _verdict == RecordVerdict::Spent);
  }

  /// The power is cut. The book is made anew from the store, in another order than things came in.
  [[nodiscard]] bool Start(const std::vector<Made>& _made, std::uint64_t _wallNanoseconds)
  {
    books.SetWallClock(_wallNanoseconds);
    Open();
    bool isWhole = true;
    for (auto index = held.rbegin(); index != held.rend(); ++index)
    {
      isWhole = IsAsItShould(_made[*index], Offer(_made[*index])) && isWhole;
    }
    return isWhole;
  }

  [[nodiscard]] std::uint64_t Now() const
  {
    return books.identity->clock.NowNanoseconds();
  }

  Books books;
  std::unique_ptr<BrokerCore::CredentialBook> book;
  std::unique_ptr<BrokerCore::Authority> rules;
  std::vector<std::size_t> held;
  std::size_t room;
};

struct Tally
{
  std::size_t histories = 0;
  std::size_t looks = 0;
  std::size_t released = 0;
  std::size_t hadToRelease = 0;
  std::size_t keptBack = 0; // looks at which something was held that gives, and it did not count
};

class World
{
public:
  World(const Household& _house, Subject _subject, std::size_t _room)
    : m_house(_house),
      m_subject(_subject),
      m_room(_room),
      m_matter(_subject == Subject::Sensitivity
                 ? Encoding::WithdrawnMatter(Encoding::TaskIsSensitive{_house.otherTask})
                 : Encoding::WithdrawnMatter(Encoding::ObjectIsStopped{.object = _house.stranger, .host = _house.devices[LAPTOP].name}))
  {
    Reset();
  }

  /// Runs one history. Empty when everything held, and otherwise what did not.
  [[nodiscard]] std::wstring Run(std::span<const Step> _steps, Tally& _tally)
  {
    if (m_isUsed)
    {
      Reset();
    }
    m_isUsed = true;
    ++_tally.histories;
    for (const Step step : _steps)
    {
      if (std::wstring fault = Do(step); !fault.empty())
      {
        return fault;
      }
      for (const std::size_t seat : {CENTER, LAPTOP})
      {
        if (std::wstring fault = Check(*m_seats[seat], m_seats[seat]->held, _tally); !fault.empty())
        {
          return std::format(L"{} on device {}", fault, seat);
        }
      }
    }
    return Onlooker(_tally);
  }

private:
  void Reset()
  {
    // A removal is in the log for good, so the devices are made anew after a history that had one.
    if (m_isRemoved || m_seats[CENTER] == nullptr)
    {
      m_seats[CENTER] = std::make_unique<Seat>(m_house, CENTER, m_room);
      m_seats[LAPTOP] = std::make_unique<Seat>(m_house, LAPTOP, m_room);
      m_onlooker = std::make_unique<Seat>(m_house, CENTER, m_room);
    }
    for (const std::size_t seat : {CENTER, LAPTOP})
    {
      m_seats[seat]->held.clear();
      m_seats[seat]->books.SetWallClock(WALL_START);
      m_seats[seat]->Open();
    }
    m_made.clear();
    m_isRemoved = false;
    m_isCenterAhead = false;
    m_isUsed = false;
  }

  [[nodiscard]] std::wstring Do(Step _step)
  {
    Seat& center = *m_seats[CENTER];
    Seat& laptop = *m_seats[LAPTOP];
    switch (_step)
    {
    case Step::Give:
      return Give(false);
    case Step::Renew:
      return Give(true);
    case Step::CenterTakes:
      return TakeBack(CENTER);
    case Step::LaptopTakes:
      return TakeBack(LAPTOP);
    case Step::LaptopTakesElsewhere:
      return TakeBack(LAPTOP, true);
    case Step::LaptopToCenter:
      return Hand(laptop, center);
    case Step::CenterToLaptop:
      return Hand(center, laptop);
    case Step::LaptopStartsBehind:
      return laptop.Start(m_made, LAPTOP_BEHIND) ? L"" : L"the laptop's store did not read at the start";
    case Step::LaptopStartsAhead:
      return laptop.Start(m_made, LAPTOP_AHEAD) ? L"" : L"the laptop's store did not read at the start";
    case Step::LaptopPutBack:
      laptop.held.clear();
      return laptop.Start(m_made, WALL_START) ? L"" : L"the laptop's store did not read at the start";
    case Step::CenterStartsAhead:
      m_isCenterAhead = !m_isCenterAhead;
      return center.Start(m_made, m_isCenterAhead ? CENTER_AHEAD : WALL_START) ? L"" : L"the center's store did not read at the start";
    case Step::LaptopRemoved:
      if (!m_isRemoved)
      {
        const auto removal =
          m_house.RootEvent(Encoding::RemoveDevice{.device = m_house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}});
        center.books.TakeEvent(removal);
        laptop.books.TakeEvent(removal);
        m_onlooker->books.TakeEvent(removal);
        m_isRemoved = true;
      }
      return L"";
    }
    return L"";
  }

  [[nodiscard]] std::wstring Hand(const Seat& _from, Seat& _to)
  {
    for (const std::size_t index : _from.held)
    {
      if (!_to.Take(m_made, index))
      {
        return L"an item was not taken";
      }
    }
    return L"";
  }

  /// The withdrawals in a set that no other in it replaces, as the harness works it out.
  [[nodiscard]] Set Standing(const std::vector<std::size_t>& _held) const
  {
    Set replaced = 0;
    Set all = 0;
    for (const std::size_t index : _held)
    {
      if (m_made[index].isWithdrawal && !m_made[index].isElsewhere)
      {
        all |= Only(index);
        replaced |= m_made[index].replaces;
      }
    }
    return all & ~replaced;
  }

  [[nodiscard]] std::vector<Hash256> NamesOf(Set _set, std::optional<std::size_t> _device, bool _isWithoutRemoved) const
  {
    std::vector<Hash256> names;
    for (std::size_t index = 0; index < m_made.size(); ++index)
    {
      const bool isLeftOut = _isWithoutRemoved && m_isRemoved && m_made[index].device == LAPTOP;
      if (Has(_set, index) && (!_device || m_made[index].device == *_device) && !isLeftOut)
      {
        names.push_back(m_made[index].name);
      }
    }
    std::ranges::sort(names);
    return names;
  }

  /// Whether a device's room is full by what it was offered: then its book holds that many, whichever they are.
  [[nodiscard]] bool IsRoomFull(const std::vector<std::size_t>& _held, std::size_t _device) const
  {
    return static_cast<std::size_t>(std::ranges::count_if(_held, [this, _device](std::size_t _index)
                                                          { return m_made[_index].isWithdrawal && m_made[_index].device == _device; })) >=
           m_room;
  }

  /// The center gives in knowledge of what its book holds, as TaskDecisions does when it drafts.
  [[nodiscard]] std::wstring Give(bool _isRenewal)
  {
    Seat& center = *m_seats[CENTER];
    Made made;
    made.device = CENTER;
    made.dated = center.Now();
    made.knowsRemoval = m_isRemoved;
    made.first = m_made.size();
    made.names = Standing(center.held);
    for (const std::size_t index : center.held)
    {
      if (m_made[index].isWithdrawal && !m_made[index].isElsewhere)
      {
        made.knows |= Only(index) | m_made[index].standsFor;
      }
    }
    Encoding::GivenAfter after;
    if (_isRenewal)
    {
      // Of the latest decision that the center made itself and still holds. It says nothing about what the center knows now.
      const auto latest = std::ranges::find_if(center.held.rbegin(), center.held.rend(), [this](std::size_t _index)
                                               { return !m_made[_index].isWithdrawal && m_made[_index].first == _index; });
      if (latest == center.held.rend())
      {
        return L"";
      }
      made.first = *latest;
    }
    else
    {
      const auto known = center.book->WhatIsKnownToEnd({&m_matter, 1});
      const bool isAnyFull = IsRoomFull(center.held, CENTER) || (IsRoomFull(center.held, LAPTOP) && !m_isRemoved);
      if (known.has_value() == isAnyFull)
      {
        return L"whether something can be given does not follow from whose room is full";
      }
      if (!known)
      {
        return L""; // nothing is given that would not count
      }
      after = *known;
      std::vector<Hash256> expected = NamesOf(made.names, {}, true);
      if (m_isRemoved)
      {
        const std::vector<Hash256> removals = center.books.identity->log.RemovalsOf(m_house.devices[LAPTOP].name);
        expected.insert(expected.end(), removals.begin(), removals.end());
        std::ranges::sort(expected);
      }
      if (after != expected)
      {
        return L"the center would not name what the harness says it has to";
      }
    }
    if (m_subject == Subject::Sensitivity)
    {
      made.item = m_house.Approved(m_house.otherTask, Encoding::MarkNotSensitive{}, 0, CENTER, made.dated, after);
    }
    else
    {
      Terms terms;
      terms.issuedAtNanoseconds = made.dated;
      terms.expiresAtNanoseconds = made.dated + 30 * DAY;
      terms.after = after;
      terms.renewalOf = _isRenewal ? std::optional(m_made[made.first].name) : std::nullopt;
      made.item = m_house.Hosting(CENTER, m_house.stranger, LAPTOP, m_house.otherTask, terms);
    }
    made.name = Encoding::NameOf(made.item);
    m_made.push_back(std::move(made));
    return center.Take(m_made, m_made.size() - 1) ? L"" : L"the center did not take what it gave";
  }

  /// A device takes back and replaces what its book says it holds of its own, as TaskDecisions::End does.
  [[nodiscard]] std::wstring TakeBack(std::size_t _device, bool _isElsewhere = false)
  {
    Seat& seat = *m_seats[_device];
    const Encoding::WithdrawnMatter matter = _isElsewhere ? Encoding::WithdrawnMatter(Encoding::TaskIsSensitive{m_house.task}) : m_matter;
    Made made;
    made.isWithdrawal = true;
    made.isElsewhere = _isElsewhere;
    made.device = _device;
    for (const std::size_t index : seat.held)
    {
      if (!_isElsewhere && m_made[index].device == _device && Has(Standing(seat.held), index))
      {
        made.replaces |= Only(index);
        made.standsFor |= Only(index) | m_made[index].standsFor;
      }
    }
    const std::vector<Hash256> replaces = seat.book->WhatReplaces(m_house.devices[_device].name, matter);
    // With a full room the book holds some of its device's withdrawals, and which ones depends on the order they came in.
    if (!_isElsewhere && !IsRoomFull(seat.held, _device) && replaces != NamesOf(made.replaces, _device, false))
    {
      return L"a device would not replace what the harness says it holds of its own";
    }
    made.item = m_house.Withdrawn(_device, matter, replaces, static_cast<std::uint8_t>(m_made.size() + 1));
    made.name = Encoding::NameOf(made.item);
    const RecordVerdict verdict = seat.Offer(made);
    if (verdict == RecordVerdict::Spent && IsRoomFull(seat.held, _device))
    {
      return L""; // it answers that there is no room, and nothing was made
    }
    if (verdict != RecordVerdict::Taken)
    {
      return L"a device did not take its own withdrawal";
    }
    seat.held.push_back(m_made.size());
    m_made.push_back(std::move(made));
    return L"";
  }

  [[nodiscard]] bool IsReleased(const Seat& _seat) const
  {
    if (m_subject == Subject::Sensitivity)
    {
      return _seat.rules->IsSensitive(m_house.otherTask) == false;
    }
    return _seat.rules->FindHosting(m_house.stranger, m_house.devices[LAPTOP].name).has_value();
  }

  /// Holds what a device says against what happened.
  [[nodiscard]] std::wstring Check(const Seat& _seat, const std::vector<std::size_t>& _held, Tally& _tally) const
  {
    const std::uint64_t now = _seat.Now();
    const bool isClockRight = now >= WALL_START && now <= WALL_START + 5 * DAY;
    const Set standing = Standing(_held);
    bool mayRelease = false;
    bool hasToRelease = false;
    bool holdsWhatGives = false;
    for (const std::size_t index : _held)
    {
      const Made& given = m_made[index];
      if (given.isWithdrawal || !std::ranges::contains(_held, given.first))
      {
        continue; // a renewal without the decision it goes back to says nothing
      }
      holdsWhatGives = true;
      const Made& first = m_made[given.first];
      // What was given after the center heard of the laptop's removal is not ended by the laptop.
      const bool isLaptopLeftOut = m_isRemoved && first.knowsRemoval;
      bool isAfterAll = !IsRoomFull(_held, CENTER) && (isLaptopLeftOut || !IsRoomFull(_held, LAPTOP));
      bool namesAllStanding = true;
      for (const std::size_t other : _held)
      {
        const Made& withdrawal = m_made[other];
        if (withdrawal.isWithdrawal && !withdrawal.isElsewhere && !(withdrawal.device == LAPTOP && isLaptopLeftOut))
        {
          isAfterAll = isAfterAll && Has(first.knows, other);
          // A device that holds an earlier withdrawal, and not the one that replaced it, can't tell that it is replaced.
          // It says no until that one arrives.
          namesAllStanding = namesAllStanding && (!Has(standing, other) || Has(first.names, other));
        }
      }
      mayRelease = mayRelease || isAfterAll;
      hasToRelease = hasToRelease || (isAfterAll && namesAllStanding && isClockRight && given.dated <= now && first.dated <= now);
    }
    const bool isReleased = IsReleased(_seat);
    ++_tally.looks;
    _tally.released += isReleased ? 1 : 0;
    _tally.hadToRelease += hasToRelease ? 1 : 0;
    _tally.keptBack += holdsWhatGives && !isReleased ? 1 : 0;
    if (isReleased && !mayRelease)
    {
      return L"released by what was given without knowledge of a withdrawal that is held, or with a room that is full";
    }
    if (!isReleased && hasToRelease)
    {
      return L"not released, although what was given knew of every withdrawal that is held";
    }
    return L"";
  }

  /// A device that took no part is given every subset of what was made, forwards and backwards.
  [[nodiscard]] std::wstring Onlooker(Tally& _tally)
  {
    Seat& onlooker = *m_onlooker;
    for (std::size_t subset = 1; subset < (std::size_t{1} << m_made.size()); ++subset)
    {
      for (const std::uint64_t look : LOOKS)
      {
        std::optional<bool> forwards;
        for (const bool isBackwards : {false, true})
        {
          onlooker.books.SetWallClock(look);
          onlooker.Open();
          onlooker.held.clear();
          for (std::size_t place = 0; place < m_made.size(); ++place)
          {
            const std::size_t index = isBackwards ? m_made.size() - 1 - place : place;
            if ((subset >> index) % 2 == 1 && !onlooker.Take(m_made, index))
            {
              return std::format(L"the onlooker did not take item {}", index);
            }
          }
          if (std::wstring fault = Check(onlooker, onlooker.held, _tally); !fault.empty())
          {
            return std::format(L"{} at the onlooker, subset {}, {}", fault, subset, isBackwards ? L"backwards" : L"forwards");
          }
          const bool isReleased = IsReleased(onlooker);
          if (forwards && *forwards != isReleased)
          {
            return std::format(L"the order of arrival changed the answer at the onlooker, subset {}", subset);
          }
          forwards = isReleased;
        }
      }
    }
    return L"";
  }

  const Household& m_house;
  Subject m_subject;
  std::size_t m_room;
  Encoding::WithdrawnMatter m_matter;
  std::array<std::unique_ptr<Seat>, DEVICE_COUNT> m_seats;
  std::unique_ptr<Seat> m_onlooker;
  std::vector<Made> m_made;
  bool m_isRemoved = false;
  bool m_isCenterAhead = false;
  bool m_isUsed = false;
};

/// Every row of `HARNESS_DEPTH` steps from a menu.
void RunEvery(Subject _subject, std::span<const Step> _menu, std::size_t _room = BrokerCore::WITHDRAWALS_PER_DEVICE_MAX)
{
  const Household house;
  World world(house, _subject, _room);
  Tally tally;
  std::array<std::size_t, HARNESS_DEPTH> choice{};
  std::array<Step, HARNESS_DEPTH> steps{};
  bool isDone = false;
  while (!isDone)
  {
    for (std::size_t place = 0; place < HARNESS_DEPTH; ++place)
    {
      steps[place] = _menu[choice[place]];
    }
    if (const std::wstring fault = world.Run(steps, tally); !fault.empty())
    {
      std::wstring history;
      for (const Step step : steps)
      {
        history += std::format(L"{}{}", history.empty() ? L"" : L"; ", NameOf(step));
      }
      Assert::Fail(std::format(L"{}. History: {}", fault, history).c_str());
    }
    std::size_t place = 0;
    while (place < HARNESS_DEPTH && ++choice[place] == _menu.size())
    {
      choice[place++] = 0;
    }
    isDone = place == HARNESS_DEPTH;
  }
  Logger::WriteMessage(std::format(L"{} histories, {} looks: {} released, of which {} had to be, and {} held back", tally.histories,
                                   tally.looks, tally.released, tally.hadToRelease, tally.keptBack)
                         .c_str());
  // A harness that never sees something released, or never sees it held back, checks nothing.
  Assert::IsTrue(tally.released > 0 && tally.hadToRelease > 0 && tally.keptBack > 0, L"the harness met only one answer");
  Assert::IsTrue(tally.hadToRelease <= tally.released);
}

} // namespace

TEST_CLASS(ApprovalOrderHarnessTests)
{
public:
  TEST_METHOD(NoHistoryReleasesATaskThatWasMarkedSensitive)
  {
    constexpr std::array MENU{Step::Give,
                              Step::CenterTakes,
                              Step::LaptopTakes,
                              Step::LaptopToCenter,
                              Step::CenterToLaptop,
                              Step::LaptopStartsBehind,
                              Step::LaptopStartsAhead,
                              Step::LaptopPutBack,
                              Step::CenterStartsAhead,
                              Step::LaptopRemoved};
    RunEvery(Subject::Sensitivity, MENU);
  }

  TEST_METHOD(NoHistoryHostsAnObjectThatWasStopped)
  {
    constexpr std::array MENU{Step::Give,
                              Step::Renew,
                              Step::CenterTakes,
                              Step::LaptopTakes,
                              Step::LaptopToCenter,
                              Step::CenterToLaptop,
                              Step::LaptopStartsBehind,
                              Step::LaptopPutBack,
                              Step::CenterStartsAhead};
    RunEvery(Subject::Hosting, MENU);
  }

  // A room for two: the second withdrawal of a device fills it, and from then on that device ends everything.
  TEST_METHOD(NoHistoryReleasesWhatADeviceWithAFullRoomMayEnd)
  {
    constexpr std::array MENU{Step::Give,           Step::CenterTakes,    Step::LaptopTakes,   Step::LaptopTakesElsewhere,
                              Step::LaptopToCenter, Step::CenterToLaptop, Step::LaptopPutBack, Step::LaptopRemoved};
    RunEvery(Subject::Sensitivity, MENU, 2);
  }
};

} // namespace Neuron::BrokerCoreTests
