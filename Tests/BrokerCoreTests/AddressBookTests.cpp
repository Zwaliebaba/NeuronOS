// Tests/BrokerCoreTests/AddressBookTests.cpp
//
// Where this device looks for the others, and how often (ADR-140): an address is a hint, what another device passes on
// never takes the place of what this one saw, and devices that are away cost a number of tries that has a bound.
#include "pch.h"
#include "CppUnitTest.h"

#include "BrokerCore/AddressBook.h"
#include "Tests/BrokerCoreTests/Household.h"

#include <cstdint>
#include <optional>
#include <vector>

using Microsoft::VisualStudio::CppUnitTestFramework::Assert;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::AddressBook;
using Encoding::PeerAddress;

constexpr std::uint64_t START = 1000 * SECOND;
constexpr std::uint64_t MINUTE = 60 * SECOND;

[[nodiscard]] Crypto::Hash256 Device(std::uint8_t _number)
{
  Crypto::Hash256 name{};
  name[0] = _number;
  return name;
}

[[nodiscard]] PeerAddress At(std::uint16_t _port)
{
  PeerAddress address;
  address.ipv6[15] = 1;
  address.portNumber = _port;
  return address;
}

} // namespace

TEST_CLASS(AddressBookTests)
{
public:
  TEST_METHOD(WithNothingKnownNobodyIsTried)
  {
    AddressBook book;
    Assert::IsFalse(book.HasAny());
    Assert::IsFalse(book.Dial(Device(1), START).has_value());
    Assert::IsFalse(book.TakeChanged().has_value());
  }

  TEST_METHOD(TheAddressItWasStartedWithIsTriedForAnyDeviceUntilASessionSaysWhoseItIs)
  {
    AddressBook book;
    book.SetHint(At(7));
    Assert::IsTrue(book.Dial(Device(1), START) == At(7));
    Assert::IsTrue(book.Dial(Device(2), START) == At(7));
    // Device 2 was found there. So device 1 is not there, and nothing is known of where it is.
    book.NoteSeen(Device(2), At(7));
    book.NoteFailed(Device(1), START + SECOND);
    Assert::IsFalse(book.HasAddressFor(Device(1)));
    Assert::IsFalse(book.Dial(Device(1), START + HOUR).has_value(), L"a device is tried at an address that is another's");
    Assert::IsTrue(book.First(Device(2)) == At(7));
  }

  TEST_METHOD(TheAddressItWasStartedWithIsTriedAlsoWhereAnOlderOneIsKept)
  {
    // Both devices moved while the other was off, and the person started this one with the other's new address.
    AddressBook book;
    book.NoteSeen(Device(1), At(7));
    static_cast<void>(book.TakeChanged());
    AddressBook again;
    again.Load(
      *Encoding::ReadDeviceAddresses(*Encoding::WriteDeviceAddresses({.devices = {{.device = Device(1), .seen = {At(7)}, .heard = {}}}})));
    again.SetHint(At(8));
    Assert::IsTrue(again.Dial(Device(1), START) == At(7));
    again.NoteFailed(Device(1), START);
    Assert::IsTrue(again.Dial(Device(1), START + MINUTE) == At(8), L"what the person typed is not tried");
    again.NoteSeen(Device(1), At(8));
    Assert::IsTrue(again.First(Device(1)) == At(8));
  }

  TEST_METHOD(ADeviceThatIsAwayIsTriedLessAndLessOften)
  {
    AddressBook book;
    book.NoteSeen(Device(1), At(7));
    std::uint64_t now = START;
    std::vector<std::uint64_t> pauses;
    for (int attempt = 0; attempt < 12; ++attempt)
    {
      Assert::IsTrue(book.Dial(Device(1), now).has_value());
      Assert::IsFalse(book.Dial(Device(1), now).has_value(), L"a second try began while the first was under way");
      book.NoteFailed(Device(1), now);
      std::uint64_t pause = 0;
      while (!book.Dial(Device(1), now + pause))
      {
        pause += SECOND;
        Assert::IsTrue(pause <= BrokerCore::DIAL_PAUSE_LAST_NANOSECONDS, L"the pause is longer than its bound");
      }
      // That try is one too: it failed as the others did.
      book.NoteFailed(Device(1), now + pause);
      pauses.push_back(pause);
      now += pause + BrokerCore::DIAL_PAUSE_LAST_NANOSECONDS;
    }
    Assert::IsTrue(pauses.front() < pauses.back());
    Assert::IsTrue(std::ranges::is_sorted(pauses));
    Assert::AreEqual(BrokerCore::DIAL_PAUSE_LAST_NANOSECONDS, pauses.back());
  }

  TEST_METHOD(OnlyASessionEndsThePauseAndWhatIsPassedOnDoesNot)
  {
    AddressBook book;
    book.NoteSeen(Device(1), At(7));
    std::uint64_t now = START;
    for (int attempt = 0; attempt < 8; ++attempt)
    {
      static_cast<void>(book.Dial(Device(1), now));
      book.NoteFailed(Device(1), now);
      now += BrokerCore::DIAL_PAUSE_LAST_NANOSECONDS;
    }
    static_cast<void>(book.Dial(Device(1), now));
    book.NoteFailed(Device(1), now);
    // A device that was stolen says, again and again, that device 1 is elsewhere. Not one more try comes of it.
    for (std::uint16_t port = 100; port < 200; ++port)
    {
      book.NoteHeard(Device(9), Device(1), At(port));
      Assert::IsFalse(book.Dial(Device(1), now + SECOND).has_value(), L"an address that was passed on ended a pause");
    }
    book.NoteSeen(Device(1), At(8));
    Assert::IsTrue(book.Dial(Device(1), now + SECOND) == At(8));
  }

  TEST_METHOD(WhatIsPassedOnIsTriedAfterWhatThisDeviceSawAndNeverTakesItsPlace)
  {
    AddressBook book;
    book.NoteSeen(Device(1), At(7));
    book.NoteHeard(Device(2), Device(1), At(20));
    book.NoteHeard(Device(3), Device(1), At(30));
    Assert::IsTrue(book.First(Device(1)) == At(7));
    std::uint64_t now = START;
    std::vector<PeerAddress> tried;
    for (int attempt = 0; attempt < 4; ++attempt)
    {
      const auto address = book.Dial(Device(1), now);
      if (!address)
      {
        Assert::Fail(L"there is none");
        return;
      }
      tried.push_back(*address);
      book.NoteFailed(Device(1), now);
      now += BrokerCore::DIAL_PAUSE_LAST_NANOSECONDS;
    }
    // Its own first, then the newest that was passed on, then the one before, and round again.
    Assert::IsTrue(tried == std::vector<PeerAddress>{At(7), At(30), At(20), At(7)});
    // What this device passes on itself is what it saw, and not what it was told.
    const auto seen = book.Seen();
    Assert::AreEqual<std::size_t>(1, seen.size());
    Assert::IsTrue(seen.front().address == At(7));
  }

  TEST_METHOD(OneTellerHoldsOnePlaceAndThePlacesAreFew)
  {
    AddressBook book;
    for (std::uint16_t port = 100; port < 200; ++port)
    {
      book.NoteHeard(Device(9), Device(1), At(port));
    }
    book.NoteHeard(Device(2), Device(1), At(20));
    for (std::uint8_t teller = 10; teller < 40; ++teller)
    {
      book.NoteHeard(Device(teller), Device(1), At(teller));
    }
    const auto kept = book.TakeChanged();
    if (!kept)
    {
      Assert::Fail(L"there is none");
      return;
    }
    Assert::AreEqual<std::size_t>(1, kept->devices.size());
    Assert::AreEqual(Encoding::HEARD_ADDRESSES_MAX, kept->devices.front().heard.size());
    Assert::IsTrue(kept->devices.front().seen.empty());
    Assert::IsTrue(Encoding::WriteDeviceAddresses(*kept).has_value(), L"the book wrote a record that does not encode");
  }

  TEST_METHOD(TriesForDevicesThatAreAwayShareOneAllowanceHoweverManyThereAre)
  {
    for (const std::uint8_t deviceCount : {std::uint8_t{8}, std::uint8_t{200}})
    {
      AddressBook book;
      for (std::uint8_t device = 1; device <= deviceCount; ++device)
      {
        book.NoteSeen(Device(device), At(device));
      }
      // Something asks for every device every second, for an hour.
      std::uint64_t dialCount = 0;
      for (std::uint64_t second = 0; second < 3600; ++second)
      {
        const std::uint64_t now = START + second * SECOND;
        for (std::uint8_t device = 1; device <= deviceCount; ++device)
        {
          if (book.Dial(Device(device), now))
          {
            ++dialCount;
            book.NoteFailed(Device(device), now);
          }
        }
      }
      const std::uint64_t bound = BrokerCore::DIAL_ALLOWANCE_MAX + 3600 * SECOND / BrokerCore::DIAL_ALLOWANCE_NANOSECONDS;
      Assert::IsTrue(dialCount <= bound, L"more tries than the allowance has");
      Assert::IsTrue(dialCount > 0);
    }
  }

  TEST_METHOD(WhatADevicePassedOnIsForgottenWhenItIsNoLongerAccepted)
  {
    AddressBook book;
    book.NoteHeard(Device(2), Device(1), At(20));
    book.NoteHeard(Device(3), Device(1), At(30));
    static_cast<void>(book.TakeChanged());
    // Device 3 was suspended: it stays a device of yours, and what it said goes.
    const std::vector<Crypto::Hash256> accepted{Device(1), Device(2)};
    book.KeepHeardFrom(accepted);
    const auto kept = book.TakeChanged();
    if (!kept)
    {
      Assert::Fail(L"there is none");
      return;
    }
    Assert::AreEqual<std::size_t>(1, kept->devices.front().heard.size());
    Assert::IsTrue(kept->devices.front().heard.front().teller == Device(2));
    book.KeepHeardFrom(accepted);
    Assert::IsFalse(book.TakeChanged().has_value(), L"nothing changed, and it is kept again");
  }

  TEST_METHOD(WhatWasKeptIsThereAfterAStartAndARemovedDeviceIsForgotten)
  {
    AddressBook book;
    book.NoteSeen(Device(1), At(7));
    book.NoteSeen(Device(2), At(8));
    book.NoteHeard(Device(1), Device(2), At(9));
    const auto kept = book.TakeChanged();
    if (!kept)
    {
      Assert::Fail(L"there is none");
      return;
    }
    Assert::IsFalse(book.TakeChanged().has_value(), L"the same record is to be kept twice");

    AddressBook again;
    again.Load(*kept);
    Assert::IsTrue(again.First(Device(1)) == At(7));
    Assert::IsTrue(again.First(Device(2)) == At(8));
    Assert::IsFalse(again.TakeChanged().has_value(), L"what was read is written back at once");
    again.Retain([](const Crypto::Hash256& _device) { return _device == Device(2); });
    Assert::IsFalse(again.HasAddressFor(Device(1)));
    const auto after = again.TakeChanged();
    if (!after)
    {
      Assert::Fail(L"there is none");
      return;
    }
    Assert::AreEqual<std::size_t>(1, after->devices.size());
  }

  TEST_METHOD(AnAddressThatAStolenDeviceClaimedOnceIsNotLostForItsOwner)
  {
    // Device 2 is here at 7, and this is the only address known. Device 3 was stolen, is on the path for one moment, and
    // answers in place of 2. Then it is gone, and is seen elsewhere.
    AddressBook book;
    book.NoteSeen(Device(2), At(7));
    book.NoteSeen(Device(3), At(7));
    book.NoteSeen(Device(3), At(9));
    Assert::IsTrue(book.HasAddressFor(Device(2)), L"one answer of another device took away the only address for good");
  }

  TEST_METHOD(RemovingTheDeviceThatClaimedAnAddressGivesItBack)
  {
    AddressBook book;
    book.NoteSeen(Device(2), At(7));
    book.NoteSeen(Device(3), At(7));
    book.Retain([](const Crypto::Hash256& _device) { return _device != Device(3); });
    Assert::IsTrue(book.HasAddressFor(Device(2)), L"the stolen device was removed, and what it did stays");
  }

  TEST_METHOD(ThePersonsAddressIsTriedAfterAStartThoughAStolenDeviceClaimedIt)
  {
    AddressBook book;
    book.SetHint(At(7));
    book.NoteSeen(Device(3), At(7));
    AddressBook again;
    again.Load(book.TakeChanged().value_or(Encoding::DeviceAddresses{}));
    again.SetHint(At(7)); // the person says it again
    Assert::IsTrue(again.HasAddressFor(Device(2)), L"the address the person typed is passed over");
  }
};

} // namespace Neuron::BrokerCoreTests
