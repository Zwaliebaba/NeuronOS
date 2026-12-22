// Tests/SessionTests/ConnectionPartsTests.cpp
//
// The parts a connection is made of, each on its own.
#include "pch.h"
#include "CppUnitTest.h"
#include "Crypto/ChaCha20Poly1305.h"
#include "Session/ArrivalLog.h"
#include "Session/NullCipher.h"
#include "Session/OutgoingMessage.h"
#include "Session/PathEstimate.h"
#include "Session/RequestWindow.h"
#include "Tests/SessionTests/SimulatedLink.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <span>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SessionTests
{

TEST_CLASS(ConnectionPartsTests)
{
public:
  TEST_METHOD(TheArrivalLogAgreesWithASetThatForgetsNothing)
  {
    SeededNumbers random(5);
    Session::ArrivalLog log;
    std::set<std::uint64_t> all;
    bool hasForgotten = false; // or may have
    std::uint64_t base = 0;
    for (std::uint32_t step = 0; step < 20'000; ++step)
    {
      base += random.Next() % 3;
      const std::uint64_t number = base + random.Next() % 90;
      // What it calls new is new. It may call a late one old, but none that is above its lowest range.
      const bool isNew = !all.contains(number);
      Assert::IsTrue(isNew || !log.IsNew(number), L"a number came twice");
      hasForgotten = hasForgotten || log.Ranges().size() == Encoding::ARRIVED_RANGES_MAX;
      const bool isRemembered = !hasForgotten || number >= log.Ranges().front().first;
      Assert::IsTrue(!isNew || !isRemembered || log.IsNew(number), L"a new number was refused");
      if (log.IsNew(number))
      {
        log.Add(number);
        all.insert(number);
      }
      // The ranges are what the encoding asks for, and name only what arrived.
      Assert::IsTrue(Encoding::WriteSessionContent({.items = {Encoding::ArrivedDatagrams{.ranges = log.Ranges()}}}).has_value());
      for (const Encoding::NumberRange& range : {log.Ranges().front(), log.Ranges().back()})
      {
        Assert::IsTrue(all.contains(range.first) && all.contains(range.last));
      }
    }
  }

  TEST_METHOD(ARangeGrowsAtBothEndsAndJoinsItsNeighbor)
  {
    Session::ArrivalLog log;
    for (const std::uint64_t number : {5u, 4u, 6u, 9u, 8u, 7u})
    {
      log.Add(number);
    }
    Assert::IsTrue(log.Ranges() == std::vector<Encoding::NumberRange>{{.first = 4, .last = 9}});
    log.Add(UINT64_MAX);
    Assert::IsFalse(log.IsNew(UINT64_MAX));
  }

  TEST_METHOD(TheRequestWindowAgreesWithASetThatForgetsNothing)
  {
    SeededNumbers random(6);
    Session::RequestWindow window;
    std::set<std::uint64_t> settled;
    std::uint64_t base = 0;
    for (std::uint32_t step = 0; step < 50'000; ++step)
    {
      base += random.Next() % 500 == 0 ? random.Next() % 3000 : random.Next() % 2;
      const std::uint64_t number = base + random.Next() % Session::REQUEST_WINDOW;
      const std::uint64_t end = settled.empty() ? 0 : *settled.rbegin() + 1;
      const bool isInside = number >= end || end - number <= Session::REQUEST_WINDOW;
      Assert::AreEqual(isInside && !settled.contains(number), window.IsOpen(number));
      window.Settle(number);
      Assert::IsFalse(window.IsOpen(number));
      if (isInside)
      {
        settled.insert(number);
      }
    }
    Assert::IsFalse(window.IsOpen(UINT64_MAX));
  }

  TEST_METHOD(AMessageSendsEachPieceAndAgainWhatWasLost)
  {
    Session::OutgoingMessage message(Bytes(2 * Encoding::MESSAGE_PIECE_BYTES + 1), 7);
    Assert::AreEqual(std::uint32_t{3}, message.PieceCount());
    Assert::AreEqual(std::size_t{1}, message.Piece(2).size());
    Assert::IsFalse(message.HasLeft());
    for (std::uint32_t index = 0; index < 3; ++index)
    {
      Assert::IsTrue(message.NextPiece() == index);
      message.OnSent();
    }
    Assert::IsTrue(message.HasLeft());
    Assert::IsFalse(message.NextPiece().has_value());
    message.OnLost(1);
    message.OnLost(1);
    message.OnLost(0);
    Assert::IsTrue(message.NextPiece() == std::uint32_t{1});
    message.OnArrived(1); // it was only late
    Assert::IsTrue(message.NextPiece() == std::uint32_t{0});
    message.OnSent();
    Assert::IsFalse(message.NextPiece().has_value());
    message.OnLost(1);
    Assert::IsFalse(message.NextPiece().has_value());
    message.OnArrived(0);
    message.OnArrived(0);
    Assert::IsFalse(message.HasArrived());
    message.OnArrived(2);
    Assert::IsTrue(message.HasArrived());
  }

  TEST_METHOD(TheProbeTimeoutFollowsTheRoundTripAndDoublesUpToACeiling)
  {
    Session::PathEstimate path;
    Assert::AreEqual(std::uint64_t{999'000'000}, path.ProbeTimeoutNanoseconds(0)); // RFC 9002: 333 ms, and half of that
    path.OnRoundTrip(20 * MILLISECOND);
    Assert::AreEqual(60 * MILLISECOND, path.ProbeTimeoutNanoseconds(0));
    Assert::AreEqual(120 * MILLISECOND, path.ProbeTimeoutNanoseconds(1));
    Assert::AreEqual(Session::PROBE_TIMEOUT_NANOSECONDS_MAX, path.ProbeTimeoutNanoseconds(1000));
    path.OnRoundTrip(28 * MILLISECOND);
    // Smoothed 21 ms, and a variation of (3 * 10 + 8) / 4 ms.
    Assert::AreEqual(21 * MILLISECOND + 38 * MILLISECOND, path.ProbeTimeoutNanoseconds(0));
  }

  TEST_METHOD(TheWindowDoublesUntilALossAndThenGrowsSlowly)
  {
    Session::PathEstimate path;
    const std::size_t start = path.WindowBytes();
    Assert::AreEqual(std::size_t{12'000}, start);
    path.OnArrived(1, start);
    Assert::AreEqual(2 * start, path.WindowBytes());
    path.OnLost(5, 10);
    path.OnLost(6, 11); // sent before the first loss was noticed, so it is the same one
    Assert::AreEqual(start, path.WindowBytes());
    path.OnArrived(9, start);
    Assert::AreEqual(start, path.WindowBytes());
    path.OnArrived(12, start);
    Assert::AreEqual(start + Encoding::DATAGRAM_BYTES_MAX, path.WindowBytes());
    for (std::uint64_t time = 100; time < 120; ++time)
    {
      path.OnLost(time, time);
    }
    Assert::AreEqual(2 * Encoding::DATAGRAM_BYTES_MAX, path.WindowBytes());
  }

  TEST_METHOD(TheNullCipherChecksItsTagAndItsSizes)
  {
    Session::NullSender sender;
    Session::NullReceiver receiver;
    const Bytes plaintext{1, 2, 3};
    Bytes sealed(plaintext.size() + Crypto::AEAD_TAG_BYTES);
    Assert::IsFalse(sender.Seal({}, plaintext, std::span(sealed).first(5)));
    Assert::IsTrue(sender.NextNumber() == std::uint64_t{0});
    Assert::IsTrue(sender.Seal({}, plaintext, sealed));
    Assert::IsTrue(sender.NextNumber() == std::uint64_t{1});
    Bytes opened(plaintext.size());
    Assert::IsTrue(receiver.Open(0, {}, sealed, opened));
    Assert::IsTrue(opened == plaintext);
    sealed.back() = 1;
    Assert::IsFalse(receiver.Open(0, {}, sealed, opened));
  }
};

} // namespace Neuron::SessionTests
