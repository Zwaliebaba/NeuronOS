// Tests/RuntimeServiceCoreTests/LockSeatTests.cpp: what the runtime does about a lock that a root security key opens
// (ADR-144, kind 2). The broker is the test's, so it answers when the test says. The lock that a typed text opens is
// run with a whole device in Tests/SystemTests/ScreenTests.cpp.
#include "pch.h"
#include "CppUnitTest.h"

#include "RuntimeServiceCore/CallBook.h"
#include "RuntimeServiceCore/LockSeat.h"

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{
namespace
{

using Encoding::DeviceLockKind;
using RuntimeServiceCore::LockSeat;

/// A seat whose broker says what the test has it say.
struct Seated
{
  struct Asked
  {
    Encoding::LockRequest request;
    LockSeat::OnLock then;
  };
  std::vector<Asked> asked;
  int changedCount = 0;
  int askedWhatThisIsCount = 0;
  std::vector<Encoding::OwnerAnswer> refused;
  LockSeat seat{{.ask = [this](const Encoding::LockRequest& _request, LockSeat::OnLock _then)
                 { asked.push_back({.request = _request, .then = std::move(_then)}); },
                 .tellSeat = [](Encoding::SeatState, const LockSeat::OnSeat&) {},
                 .askWhatThisIs = [this] { ++askedWhatThisIsCount; },
                 .nowNanoseconds = [] { return std::uint64_t{0}; },
                 .onChanged = [this] { ++changedCount; },
                 .say = [](const std::string&, bool) {},
                 .sayRefused = [this](const Encoding::OwnerAnswer& _answer) { refused.push_back(_answer); }}};

  /// Locked, with the ways in that the broker named.
  void BeginWith(std::vector<DeviceLockKind> _waysIn)
  {
    seat.Begin();
    Assert::AreEqual(std::size_t{1}, asked.size());
    const Encoding::LockResult state{Encoding::LockStateShown{.standing = Encoding::LockStanding::Locked, .waysIn = std::move(_waysIn)}};
    std::exchange(asked, {}).front().then({.outcome = PCode::Outcome::Done, .detail = 0, .body = {}}, &state);
  }
};

} // namespace

TEST_CLASS(LockSeatTests)
{
public:
  TEST_METHOD(ASecurityKeyIsAskedWithNothingTypedAndThePageSaysSoUntilItAnswers)
  {
    Seated seated;
    seated.BeginWith({DeviceLockKind::SecurityKeyAfterPin});
    seated.seat.Unlock(DeviceLockKind::SecurityKeyAfterPin, {});
    Assert::AreEqual(std::size_t{1}, seated.asked.size());
    const auto* unlock = std::get_if<Encoding::AskUnlock>(&seated.asked.front().request);
    Assert::IsTrue(unlock != nullptr && unlock->kind == DeviceLockKind::SecurityKeyAfterPin && unlock->typed.empty());
    const auto shows = [&seated] { return seated.seat.Shown().value_or(Views::ShownLock{}); };
    Assert::IsTrue(shows().isAsked && shows().isSecurityKeyAsked);

    // While it is asked, no second question goes out.
    seated.seat.Unlock(DeviceLockKind::SecurityKeyAfterPin, {});
    Assert::AreEqual(std::size_t{1}, seated.asked.size());

    // Nobody touched the key: the page offers the button again, and says what the broker answered.
    std::exchange(seated.asked, {})
      .front()
      .then(
        {.outcome = PCode::Outcome::Rejected, .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::WrongLockSecret), .body = {}},
        nullptr);
    Assert::IsTrue(seated.seat.Shown().has_value() && !shows().isAsked && !shows().isSecurityKeyAsked);
    Assert::AreEqual(std::size_t{1}, seated.refused.size());

    // It opened: there is no lock page any more, and the runtime asks what this device is.
    seated.seat.Unlock(DeviceLockKind::SecurityKeyAfterPin, {});
    const Encoding::LockResult opened{Encoding::DeviceUnlocked{}};
    std::exchange(seated.asked, {}).front().then({.outcome = PCode::Outcome::Done, .detail = 0, .body = {}}, &opened);
    Assert::IsFalse(seated.seat.Shown().has_value());
    Assert::AreEqual(1, seated.askedWhatThisIsCount);
  }

  TEST_METHOD(AWayInThatIsTypedIsNotShownAsASecurityKeys)
  {
    Seated seated;
    seated.BeginWith({DeviceLockKind::StandIn});
    Views::TypedSecret typed;
    const std::array<std::uint8_t, 6> letters{'4', '8', '2', '9', '1', '3'};
    Assert::IsTrue(typed.Add(letters));
    seated.seat.Unlock(DeviceLockKind::StandIn, std::move(typed));
    Assert::IsTrue(seated.seat.Shown().has_value() && seated.seat.Shown()->isAsked && !seated.seat.Shown()->isSecurityKeyAsked);
  }

  TEST_METHOD(ACallForASecurityKeyWaitsAsLongAsAPersonNeeds)
  {
    RuntimeServiceCore::CallBook calls;
    calls.SetNow({.monotonicNanoseconds = 1'000, .wallNanoseconds = 0});
    calls.AskBroker(Encoding::TellSeat{}, [](std::optional<Encoding::RuntimeToBrokerAnswer>&&) {});
    calls.AskBrokerFor(RuntimeServiceCore::SECURITY_KEY_UNLOCK_NANOSECONDS, Encoding::TellSeat{},
                       [](std::optional<Encoding::RuntimeToBrokerAnswer>&&) {});
    std::vector<std::uint64_t> deadlines;
    for (const RuntimeServiceCore::Output& output : calls.TakeOutputs())
    {
      if (const auto* call = std::get_if<RuntimeServiceCore::OutgoingCall>(&output))
      {
        deadlines.push_back(call->deadlineNanoseconds);
      }
    }
    Assert::AreEqual(std::size_t{2}, deadlines.size());
    Assert::AreEqual(std::uint64_t{1'000} + 30'000'000'000, deadlines[0]);
    Assert::AreEqual(std::uint64_t{1'000} + RuntimeServiceCore::SECURITY_KEY_UNLOCK_NANOSECONDS, deadlines[1]);
    // The broker waits 125 seconds for the key (BrokerCore/SecurityKeyAsker.h), so its answer comes before the call ends.
    Assert::IsTrue(RuntimeServiceCore::SECURITY_KEY_UNLOCK_NANOSECONDS > 125'000'000'000);
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
