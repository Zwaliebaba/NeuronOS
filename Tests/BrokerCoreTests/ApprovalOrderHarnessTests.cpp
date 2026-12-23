// Tests/BrokerCoreTests/ApprovalOrderHarnessTests.cpp
//
// The rule that says whether a withdrawal ends an approval (ADR-086), run against every history up to a depth. A history
// is a row of steps from a menu: the center, which decides the task, gives; the center or the laptop takes back; one
// hands the other all it holds; a device starts again with its clock set wrong; the laptop is removed. The harness
// itself knows what happened in which order, which no device does, and holds every device against that after each
// step. At the end of a history a device that took no part is given every subset of what was made, in two orders and
// at two times of day.
//
// What has to hold:
//   - Nothing is released by something that was given without knowledge of a withdrawal the device holds. Knowledge is
//     what the harness saw arrive at the center before it gave, and never a date.
//   - What was given in knowledge of every withdrawal a device holds does release, when the device holds what it names.
//   - A device's withdrawals bear rising numbers, across starts and whatever its clock says.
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

// How many steps a history has. The build server runs depth 4 on every change, and depth 3 under the address sanitizer,
// where a signature takes tens of milliseconds. A deeper run is made by hand with NEURON_APPROVAL_HARNESS_DEPTH defined,
// and ADR-086 gives the figures of the last one.
#if defined(NEURON_APPROVAL_HARNESS_DEPTH)
constexpr std::size_t HARNESS_DEPTH = NEURON_APPROVAL_HARNESS_DEPTH;
#elif defined(__SANITIZE_ADDRESS__)
constexpr std::size_t HARNESS_DEPTH = 3;
#else
constexpr std::size_t HARNESS_DEPTH = 4;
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
  Give,           // the center approves, or decides to host
  Renew,          // the center renews its latest decision. Only where decisions are made
  CenterTakes,    // the center takes back
  LaptopTakes,    // the laptop takes back
  LaptopToCenter, // the center is handed all the laptop holds
  CenterToLaptop,
  LaptopStartsBehind,
  LaptopStartsAhead,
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
  case Step::LaptopToCenter:
    return L"laptop to center";
  case Step::CenterToLaptop:
    return L"center to laptop";
  case Step::LaptopStartsBehind:
    return L"laptop starts, clock behind";
  case Step::LaptopStartsAhead:
    return L"laptop starts, clock ahead";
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

/// Something that was made in a history, with what the harness knows of how it came about.
struct Made
{
  Credential item;
  Hash256 name{};
  bool isWithdrawal = false;
  std::size_t device = CENTER; // who signed it
  std::uint64_t count = 0;     // a withdrawal: the how-manieth of its device
  std::uint64_t number = 0;    // a withdrawal: the number it bears
  std::uint64_t dated = 0;
  // What gives: how many of each device's withdrawals had reached the center when it was made, and whether the removal had.
  std::array<std::uint64_t, DEVICE_COUNT> knows{};
  bool knowsRemoval = false;
  std::size_t first = 0; // the decision a renewal goes back to, or itself
};

/// One device: its log and clock, the book it would have after a start, and what its store holds.
class Seat
{
public:
  Seat(const Household& _house, std::size_t _self)
    : books(_house, _self)
  {
    Open();
  }

  void Open()
  {
    BrokerCore::LocalIdentity& identity = *books.identity;
    book = std::make_unique<BrokerCore::CredentialBook>(identity.log, identity.clock);
    rules =
      std::make_unique<BrokerCore::Authority>(identity.log, *book, identity.creations, identity.chains, identity.clock, identity.orders);
  }

  [[nodiscard]] bool Holds(std::size_t _made) const
  {
    return std::ranges::contains(held, _made);
  }

  /// False when the book did not take it, which no item of a history may meet.
  [[nodiscard]] bool Take(const std::vector<Made>& _made, std::size_t _index)
  {
    if (Holds(_index))
    {
      return true;
    }
    held.push_back(_index);
    return book->Take(Household::Together({_made[_index].item})).verdicts.front() == RecordVerdict::Taken;
  }

  /// The power is cut. The book is made anew from the store, in another order than things came in.
  [[nodiscard]] bool Start(const std::vector<Made>& _made, std::uint64_t _wallNanoseconds)
  {
    books.SetWallClock(_wallNanoseconds);
    Open();
    bool isWhole = true;
    for (auto index = held.rbegin(); index != held.rend(); ++index)
    {
      isWhole = book->Take(Household::Together({_made[*index].item})).verdicts.front() == RecordVerdict::Taken && isWhole;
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
  World(const Household& _house, Subject _subject)
    : m_house(_house),
      m_subject(_subject),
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
      m_seats[CENTER] = std::make_unique<Seat>(m_house, CENTER);
      m_seats[LAPTOP] = std::make_unique<Seat>(m_house, LAPTOP);
      m_onlooker = std::make_unique<Seat>(m_house, CENTER);
    }
    for (const std::size_t seat : {CENTER, LAPTOP})
    {
      m_seats[seat]->held.clear();
      m_seats[seat]->books.SetWallClock(WALL_START);
      m_seats[seat]->Open();
    }
    m_made.clear();
    m_counts = {};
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
    case Step::LaptopToCenter:
      return Hand(laptop, center);
    case Step::CenterToLaptop:
      return Hand(center, laptop);
    case Step::LaptopStartsBehind:
      return laptop.Start(m_made, LAPTOP_BEHIND) ? L"" : L"the laptop's store did not read at the start";
    case Step::LaptopStartsAhead:
      return laptop.Start(m_made, LAPTOP_AHEAD) ? L"" : L"the laptop's store did not read at the start";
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

  /// The center gives in knowledge of what its book holds, as TaskDecisions does when it drafts.
  [[nodiscard]] std::wstring Give(bool _isRenewal)
  {
    Seat& center = *m_seats[CENTER];
    Made made;
    made.device = CENTER;
    made.dated = center.Now();
    made.knowsRemoval = m_isRemoved;
    made.first = m_made.size();
    for (const std::size_t index : center.held)
    {
      const Made& held = m_made[index];
      if (held.isWithdrawal)
      {
        made.knows[held.device] = std::max(made.knows[held.device], held.count);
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
      made.knows = m_made[*latest].knows;
      made.knowsRemoval = m_made[*latest].knowsRemoval;
    }
    else
    {
      const auto known = center.book->WhatIsKnownToEnd({&m_matter, 1});
      if (!known)
      {
        return L"what is known to end it has no room";
      }
      after = *known;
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

  /// A device takes back with the number its book says is next, as TaskDecisions::End does.
  [[nodiscard]] std::wstring TakeBack(std::size_t _device)
  {
    Seat& seat = *m_seats[_device];
    const auto number = seat.book->NextWithdrawalNumber(m_house.devices[_device].name, m_matter);
    if (!number)
    {
      return L"no number is left";
    }
    for (const Made& earlier : m_made)
    {
      if (earlier.isWithdrawal && earlier.device == _device && earlier.number >= *number)
      {
        return L"a device's later withdrawal does not bear a greater number";
      }
    }
    Made made;
    made.isWithdrawal = true;
    made.device = _device;
    made.count = ++m_counts[_device];
    made.number = *number;
    made.dated = seat.Now();
    made.item = m_house.Withdrawn(_device, m_matter, *number, made.dated, static_cast<std::uint8_t>(m_made.size() + 1));
    made.name = Encoding::NameOf(made.item);
    m_made.push_back(std::move(made));
    return seat.Take(m_made, m_made.size() - 1) ? L"" : L"a device did not take its own withdrawal";
  }

  [[nodiscard]] bool IsReleased(const Seat& _seat) const
  {
    if (m_subject == Subject::Sensitivity)
    {
      return _seat.rules->IsSensitive(m_house.otherTask) == false;
    }
    return _seat.rules->FindHosting(m_house.stranger, m_house.devices[LAPTOP].name).has_value();
  }

  /// Whether something was given in knowledge of a withdrawal, as the harness saw it happen.
  [[nodiscard]] bool WasGivenAfter(const Made& _given, const Made& _withdrawal) const
  {
    return (_withdrawal.device == LAPTOP && m_isRemoved && _given.knowsRemoval) || _given.knows[_withdrawal.device] >= _withdrawal.count;
  }

  /// Holds what a device says against what happened.
  [[nodiscard]] std::wstring Check(const Seat& _seat, const std::vector<std::size_t>& _held, Tally& _tally) const
  {
    const std::uint64_t now = _seat.Now();
    const bool isClockRight = now >= WALL_START && now <= WALL_START + 5 * DAY;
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
      bool isAfterAll = true;
      bool holdsWhatItNames = true;
      for (std::size_t device = 0; device < DEVICE_COUNT; ++device)
      {
        bool holdsAny = false;
        bool holdsNamed = false;
        for (const std::size_t other : _held)
        {
          const Made& withdrawal = m_made[other];
          if (withdrawal.isWithdrawal && withdrawal.device == device)
          {
            holdsAny = true;
            holdsNamed = holdsNamed || withdrawal.count == first.knows[device];
            isAfterAll = isAfterAll && WasGivenAfter(first, withdrawal);
          }
        }
        // A device that holds an earlier withdrawal than the one that is named can't tell that the named one stands for
        // it. It says no until that one arrives.
        const bool isLeftOut = device == LAPTOP && m_isRemoved && first.knowsRemoval;
        holdsWhatItNames = holdsWhatItNames && (!holdsAny || holdsNamed || isLeftOut);
      }
      mayRelease = mayRelease || isAfterAll;
      hasToRelease = hasToRelease || (isAfterAll && holdsWhatItNames && isClockRight && given.dated <= now && first.dated <= now);
    }
    const bool isReleased = IsReleased(_seat);
    ++_tally.looks;
    _tally.released += isReleased ? 1 : 0;
    _tally.hadToRelease += hasToRelease ? 1 : 0;
    _tally.keptBack += holdsWhatGives && !isReleased ? 1 : 0;
    if (isReleased && !mayRelease)
    {
      return L"released by what was given without knowledge of a withdrawal that is held";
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
  Encoding::WithdrawnMatter m_matter;
  std::array<std::unique_ptr<Seat>, DEVICE_COUNT> m_seats;
  std::unique_ptr<Seat> m_onlooker;
  std::vector<Made> m_made;
  std::array<std::uint64_t, DEVICE_COUNT> m_counts{};
  bool m_isRemoved = false;
  bool m_isCenterAhead = false;
  bool m_isUsed = false;
};

/// Every row of `HARNESS_DEPTH` steps from a menu.
void RunEvery(Subject _subject, std::span<const Step> _menu)
{
  const Household house;
  World world(house, _subject);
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
    constexpr std::array menu{Step::Give,           Step::CenterTakes,        Step::LaptopTakes,       Step::LaptopToCenter,
                              Step::CenterToLaptop, Step::LaptopStartsBehind, Step::LaptopStartsAhead, Step::CenterStartsAhead,
                              Step::LaptopRemoved};
    RunEvery(Subject::Sensitivity, menu);
  }

  TEST_METHOD(NoHistoryHostsAnObjectThatWasStopped)
  {
    constexpr std::array menu{Step::Give,
                              Step::Renew,
                              Step::CenterTakes,
                              Step::LaptopTakes,
                              Step::LaptopToCenter,
                              Step::CenterToLaptop,
                              Step::LaptopStartsBehind,
                              Step::LaptopStartsAhead,
                              Step::CenterStartsAhead};
    RunEvery(Subject::Hosting, menu);
  }
};

} // namespace Neuron::BrokerCoreTests
