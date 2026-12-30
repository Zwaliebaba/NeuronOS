// Tests/SystemTests/JoinedMachineTests.cpp
//
// A machine with an empty store joins by a code (ADR-076, "Pairing by code"; ADR-125), between whole installations:
// every object store, gate and broker runs as its own main runs it, and the stores are the real ones. The person is
// played at both screens by the stand-in of Tests/SystemTests/Homes.h, and the holder of the root key by the fixture's
// first root key.
//
// An installation knows one address at which it finds its other devices (the launcher's --peer). So the center is
// started with the new machine's address, and the new machine with the center's. The edge stays the node it is and
// reaches the center as before; the center does not reach the edge while this runs.
#include "pch.h"
#include "Tests/SystemTests/Homes.h"

#include "BrokerCore/Adopting.h"
#include "Crypto/KeyWrap.h"
#include "Crypto/SigningKey.h"
#include "Crypto/XWing.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/DeviceAddresses.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PairingRequest.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Tools/FixtureCore/FixtureKeys.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SystemTests
{
namespace
{

constexpr std::uint64_t FAR_AHEAD_SECONDS = 4'000'000'000; // the year 2096
constexpr std::uint64_t NANOSECOND = 1;
constexpr std::string_view NO_DEVICE_YET = "no device of anyone's yet";
constexpr std::string_view CODE_LINE = "Pairing code: ";
constexpr std::string_view IS_A_DEVICE_NOW = "This machine is a device of yours now";
constexpr std::string_view BROKER_IS_READY = "The identity broker is ready. "; // as a device: a machine that is none says more

/// The household at the moment a machine is to join: the center runs with the stand-in for the screen, and the new
/// machine runs and is nobody's.
struct Joining
{
  Homes homes{1};
  std::size_t extraCount = 0;

  /// The demonstrator has run first, so that the center holds an app's content and the edge's work.
  void StartAfterTheDemonstrator()
  {
    homes.Launch(At::Center);
    homes.Launch(At::Edge);
    homes.RequireSaid(At::Edge, "program 1 ended with status 0", 200 * SECOND);
    homes.Stop(At::Center);
    Start();
  }
  void Start()
  {
    homes.PutScreen(At::Center);
    homes.SetPeer(At::Center, At::Newcomer);
    homes.SetPeer(At::Newcomer, At::Center);
    homes.Launch(At::Center);
    homes.Launch(At::Newcomer);
    homes.RequireSaid(At::Newcomer, NO_DEVICE_YET, 60 * SECOND);
  }

  /// The same, and nobody is given an address but the edge, which is given the center's: the center and the new machine
  /// start with none (ADR-140).
  void StartWithOneAddress()
  {
    homes.Launch(At::Center);
    homes.Launch(At::Edge);
    homes.RequireSaid(At::Edge, "program 1 ended with status 0", 200 * SECOND);
    homes.Stop(At::Center);
    homes.PutScreen(At::Center);
    homes.ClearPeer(At::Center);
    homes.ClearPeer(At::Newcomer);
    homes.Launch(At::Center);
    homes.Launch(At::Newcomer);
    homes.RequireSaid(At::Newcomer, NO_DEVICE_YET, 60 * SECOND);
  }
  /// Nobody is given an address, and the center and the new machine have the same port number, as two installations
  /// have that nobody set up otherwise. The edge does not run.
  void StartWithNoAddress(std::uint16_t _newcomersPort)
  {
    homes.PutScreen(At::Center);
    homes.ClearPeer(At::Center);
    homes.ClearPeer(At::Newcomer);
    homes.SetPort(At::Newcomer, _newcomersPort);
    homes.Launch(At::Center);
    homes.Launch(At::Newcomer);
    homes.RequireSaid(At::Newcomer, NO_DEVICE_YET, 60 * SECOND);
  }
  /// The new machine becomes a home device, by a code and a root key's signature. Its name.
  Hash256 Join()
  {
    const Encoding::AdmittedKeys admitted = TypeEverything();
    const Hash256 device = Add(admitted);
    RequireJoined(device);
    return device;
  }

  // ── Where the devices are (ADR-140) ──

  /// Where the store at a machine says each device was, by what a session of that machine's own showed.
  [[nodiscard]] std::map<Hash256, Encoding::PeerAddress> SeenAt(At _at) const
  {
    std::map<Hash256, Encoding::PeerAddress> seen;
    const auto kept = homes.KeptAt(_at, Encoding::KEPT_DEVICE_ADDRESSES);
    const auto addresses = kept ? Encoding::ReadDeviceAddresses(*kept) : std::unexpected(Encoding::EncodingFault{});
    for (const Encoding::AddressesOfDevice& device : addresses ? addresses->devices : std::vector<Encoding::AddressesOfDevice>{})
    {
      if (!device.seen.empty())
      {
        seen[device.device] = device.seen.front();
      }
    }
    return seen;
  }
  /// Each of the three has seen the two others where they are now.
  void RequireAllSeeEachOther(const Hash256& _newDevice)
  {
    const std::array<std::pair<At, Hash256>, 3> devices{std::pair{At::Center, Fixture().names.centerDevice},
                                                        std::pair{At::Edge, Fixture().names.edgeDevice},
                                                        std::pair{At::Newcomer, _newDevice}};
    const auto missing = [&]() -> std::string
    {
      for (const auto& [at, self] : devices)
      {
        const std::map<Hash256, Encoding::PeerAddress> seen = SeenAt(at);
        for (const auto& [other, device] : devices)
        {
          const auto found = seen.find(device);
          if (other != at && (found == seen.end() || found->second != homes.AddressNow(other)))
          {
            return std::format("{} has not seen {} where it is", SPOKEN[static_cast<std::size_t>(at)],
                               SPOKEN[static_cast<std::size_t>(other)]);
          }
        }
      }
      return {};
    };
    if (!Becomes([&] { return missing().empty(); }, 600 * SECOND))
    {
      homes.Fail(missing());
    }
  }

  // ── The desks ──

  template <class Result> [[nodiscard]] Result Pairing(At _at, const Encoding::PairingRequest& _request)
  {
    const Encoding::OwnerAnswer answer = homes.AskDesk(_at, Encoding::OwnerDesk::Pairing, *Encoding::WritePairingRequest(_request));
    const auto result =
      answer.outcome == PCode::Outcome::Done ? Encoding::ReadPairingResult(answer.body) : std::unexpected(Encoding::EncodingFault{});
    if (!result || !std::holds_alternative<Result>(*result))
    {
      homes.Fail(std::format("the pairing desk did not do what it was asked: outcome {}, detail {}", static_cast<unsigned>(answer.outcome),
                             answer.detail));
    }
    return std::get<Result>(*result);
  }
  template <class Result> [[nodiscard]] Result Identity(At _at, const Encoding::IdentityRequest& _request)
  {
    const Encoding::OwnerAnswer answer = homes.AskDesk(_at, Encoding::OwnerDesk::Identity, *Encoding::WriteIdentityRequest(_request));
    const auto result =
      answer.outcome == PCode::Outcome::Done ? Encoding::ReadIdentityResult(answer.body) : std::unexpected(Encoding::EncodingFault{});
    if (!result || !std::holds_alternative<Result>(*result))
    {
      homes.Fail(std::format("the identity desk did not do what it was asked: outcome {}, detail {}", static_cast<unsigned>(answer.outcome),
                             answer.detail));
    }
    return std::get<Result>(*result);
  }

  // ── What the person does ──

  /// The code the new machine shows last.
  [[nodiscard]] std::uint32_t Code(std::size_t _shownBefore)
  {
    if (!homes.RunUntil([&] { return homes.LinesOf(At::Newcomer, CODE_LINE).size() > _shownBefore; }, 60 * SECOND))
    {
      homes.Fail("the joining machine showed no code");
    }
    const std::string line = homes.LinesOf(At::Newcomer, CODE_LINE).back();
    const std::string_view digits = std::string_view(line).substr(line.find(CODE_LINE) + CODE_LINE.size(), 6);
    std::uint32_t code = 0;
    std::from_chars(digits.data(), digits.data() + digits.size(), code);
    return code;
  }
  /// Everything the person types at both machines, up to the moment a root key is to sign. What the center admits.
  /// With no address typed, the new machine has the number alone and looks for the center on its local network.
  [[nodiscard]] Encoding::AdmittedKeys TypeEverything(bool _isAddressTyped = true)
  {
    const std::size_t shownBefore = homes.LinesOf(At::Newcomer, CODE_LINE).size();
    const std::uint32_t number = Pairing<Encoding::PairingIsOpen>(At::Center, Encoding::AskOpenPairing{}).number;
    static_cast<void>(Pairing<Encoding::JoinBegun>(
      At::Newcomer, _isAddressTyped ? Encoding::PairingRequest(Encoding::AskJoin{.address = AddressOf(At::Center), .number = number})
                                    : Encoding::PairingRequest(Encoding::AskJoinNear{.number = number})));
    const std::uint32_t code = Code(shownBefore);
    // The machine shows its code before what it opened has arrived at the device, so a code typed at once may wait.
    Encoding::CodeTyped typed = Pairing<Encoding::CodeTyped>(At::Center, Encoding::AskTypeCode{code});
    for (int attempt = 0; attempt < 20 && typed.verdict == Encoding::CodeVerdict::Waiting; ++attempt)
    {
      homes.Wait(SECOND);
      typed = Pairing<Encoding::CodeTyped>(At::Center, Encoding::AskTypeCode{code});
    }
    if (typed.verdict != Encoding::CodeVerdict::Matches || !typed.admitted)
    {
      homes.Fail(std::format("the code did not match: verdict {}", static_cast<unsigned>(typed.verdict)));
    }
    // The new machine takes the second number once the center has taken what it opened.
    const Bytes confirm = *Encoding::WritePairingRequest(Encoding::AskConfirmJoin{typed.admitted->confirmation});
    Encoding::OwnerAnswer answer = homes.AskDesk(At::Newcomer, Encoding::OwnerDesk::Pairing, confirm);
    for (int attempt = 0; attempt < 20 && answer.outcome == PCode::Outcome::Rejected && !DeviceAt(At::Newcomer); ++attempt)
    {
      homes.Wait(SECOND);
      answer = homes.AskDesk(At::Newcomer, Encoding::OwnerDesk::Pairing, confirm);
    }
    const auto confirmed =
      answer.outcome == PCode::Outcome::Done ? Encoding::ReadPairingResult(answer.body) : std::unexpected(Encoding::EncodingFault{});
    const auto* right = confirmed ? std::get_if<Encoding::JoinConfirmed>(&*confirmed) : nullptr;
    // Where a root key has signed for its keys before, the machine is a device at once, and its broker has started
    // again before the screen heard the answer.
    if ((right == nullptr || !right->isRight) && !DeviceAt(At::Newcomer))
    {
      homes.Fail("the new machine did not take the second number");
    }
    return *typed.admitted;
  }
  /// The root key signs an event that the broker at one device prepared, and that device takes it. THE KEY IS NO SECRET.
  Hash256 SignAt(At _at, const Encoding::KeyEventWish& _wish)
  {
    const Hash256 rootKey = FixtureCore::RootKeyName(FIXTURE_SEED, FixtureCore::FixtureRootKey::One).value_or(Hash256{});
    const auto prepared = Identity<Encoding::EventPrepared>(_at, Encoding::AskPrepare{.rootKey = rootKey, .wish = _wish});
    const auto event = FixtureCore::SignWithRootKey(FIXTURE_SEED, FixtureCore::FixtureRootKey::One, prepared.event);
    Assert::IsTrue(event.has_value());
    const auto submitted = Identity<Encoding::EventSubmitted>(_at, Encoding::AskSubmit{*event});
    if (submitted.verdict != Encoding::RecordVerdict::Taken || !submitted.counts)
    {
      homes.Fail("an event that the root key signed does not count");
    }
    return Crypto::HashOf(Crypto::HashKind::KeyEvent, prepared.event);
  }
  /// The event that adds the keys the code admitted, as a home device somebody sits at.
  Hash256 Add(const Encoding::AdmittedKeys& _keys)
  {
    return SignAt(At::Center, Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                  .nodePlace = std::nullopt,
                                                  .isInteractive = true,
                                                  .signingKeys = _keys.signingKeys,
                                                  .unwrappingKeys = _keys.unwrappingKeys});
  }
  /// One more event in the log: a node that is added and never runs. Its keys are no secret.
  Hash256 AddANodeThatNeverRuns(At _at)
  {
    const std::string purpose = std::format("a node that never runs, {}", extraCount++);
    const Hash256 seed = FixtureCore::FixtureSecret(FIXTURE_SEED, purpose);
    const Crypto::SigningKey signing(seed);
    const Crypto::PublicKeyView signingKey = signing.PublicKey();
    const Crypto::XWingPrivateKey unwrapping{std::span<const std::uint8_t, Crypto::XWING_SEED_BYTES>(seed)};
    const auto unwrappingKey = unwrapping.PublicKey();
    return SignAt(_at, Encoding::AddDevice{
                         .role = Encoding::DeviceRole::Node,
                         .nodePlace = Encoding::NodePlace::OnPremises,
                         .isInteractive = false,
                         .signingKeys = {.keys = {{.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519),
                                                   .bytes = {signingKey.bytes.begin(), signingKey.bytes.end()}}}},
                         .unwrappingKeys = {
                           .keys = {{.algorithm = Crypto::WRAP_ALGORITHM_XWING, .bytes = {unwrappingKey.begin(), unwrappingKey.end()}}}}});
  }

  // ── What a machine is ──

  /// The device the new machine's store says it is, if it says so.
  [[nodiscard]] std::optional<Encoding::DeviceKeys> DeviceAt(At _at) const
  {
    const auto kept = homes.KeptAt(_at, Encoding::KEPT_DEVICE_KEYS);
    return kept ? Encoding::ReadKeptDeviceKeys(*kept) : std::nullopt;
  }
  [[nodiscard]] bool HoldsEvent(At _at, const Hash256& _event) const
  {
    for (const Bytes& event : homes.KeyEventsAt(_at))
    {
      if (Crypto::HashOf(Crypto::HashKind::KeyEvent, event) == _event)
      {
        return true;
      }
    }
    return false;
  }
  /// Looks twice a second: reading a whole store at every step of the simulation would take the test's time.
  [[nodiscard]] bool Becomes(const std::function<bool()>& _isSo, std::uint64_t _nanosecondsMax)
  {
    for (std::uint64_t waited = 0; waited < _nanosecondsMax; waited += SECOND / 2)
    {
      if (_isSo())
      {
        return true;
      }
      homes.Wait(SECOND / 2);
    }
    return _isSo();
  }
  void RequireEvent(At _at, const Hash256& _event, std::string_view _what)
  {
    if (!Becomes([&] { return HoldsEvent(_at, _event); }, 300 * SECOND))
    {
      homes.Fail(_what);
    }
  }
  /// The new machine has become a device, and its installation runs again as one.
  void RequireJoined(const Hash256& _device)
  {
    homes.RequireSaid(At::Newcomer, IS_A_DEVICE_NOW, 120 * SECOND);
    const std::size_t readyBefore = homes.LinesOf(At::Newcomer, BROKER_IS_READY).size();
    if (!homes.RunUntil([&] { return homes.LinesOf(At::Newcomer, BROKER_IS_READY).size() > readyBefore; }, 120 * SECOND))
    {
      homes.Fail("the new device's broker did not start again");
    }
    RequireIsTheDevice(_device);
  }
  void RequireIsTheDevice(const Hash256& _device)
  {
    const std::optional<Encoding::DeviceKeys> keys = DeviceAt(At::Newcomer);
    if (!keys || keys->identity != Fixture().names.identity || keys->device != _device)
    {
      homes.Fail("the new machine's store does not say that it is the device that was added");
    }
    Assert::IsFalse(homes.KeptAt(At::Newcomer, Encoding::KEPT_MACHINE_KEYS).has_value(), L"it still holds its keys as nobody's machine");
    Assert::IsTrue(HoldsEvent(At::Newcomer, _device), L"a device does not hold the event that adds it");
  }
  /// What the new device signed itself is at the center, and what a root key signs at the center now comes to it.
  void RequireBothSync()
  {
    if (!Becomes(
          [&]
          {
            const std::set<Bytes> there = homes.CredentialsAt(At::Center);
            return std::ranges::all_of(homes.CredentialsAt(At::Newcomer), [&there](const Bytes& _held) { return there.contains(_held); });
          },
          300 * SECOND))
    {
      homes.Fail("the center does not hold the new device's certificate");
    }
    const Hash256 signedNow = AddANodeThatNeverRuns(At::Center);
    RequireEvent(At::Newcomer, signedNow, "what a root key signed at the center did not reach the new device");
  }
};

} // namespace

TEST_CLASS(JoinedMachineTests)
{
public:
  TEST_METHOD(ThreeDevicesFindEachOtherFromOneAddressAndAfterAStartFromNone)
  {
    Joining joining;
    joining.StartWithOneAddress();
    Homes& homes = joining.homes;
    // The new machine is told the center's address by the person, as the pairing has it, and nothing else.
    const Hash256 device = joining.Join();
    joining.RequireAllSeeEachOther(device);

    // The edge and the new device were never given each other's address. With the center off, what is signed at the
    // one reaches the other.
    homes.Stop(At::Center);
    const Hash256 withoutTheCenter = joining.AddANodeThatNeverRuns(At::Newcomer);
    joining.RequireEvent(At::Edge, withoutTheCenter, "the new device and the edge do not reach each other without the center");

    // Every machine starts again with no address on its command line, and they find each other by what they kept.
    homes.Stop(At::Edge);
    homes.Stop(At::Newcomer);
    homes.ClearPeer(At::Edge);
    for (const At at : {At::Newcomer, At::Edge, At::Center})
    {
      homes.Launch(at);
    }
    const Hash256 afterTheStart = joining.AddANodeThatNeverRuns(At::Center);
    joining.RequireEvent(At::Newcomer, afterTheStart, "after a start with no address the new device is not found");
    joining.RequireEvent(At::Edge, afterTheStart, "after a start with no address the edge is not found");
    homes.Stop(At::Center);
    const Hash256 again = joining.AddANodeThatNeverRuns(At::Newcomer);
    joining.RequireEvent(At::Edge, again, "after a start with no address the new device and the edge do not reach each other");
  }

  TEST_METHOD(ADeviceThatComesBackAtAnotherAddressIsFound)
  {
    Joining joining;
    joining.StartWithOneAddress();
    Homes& homes = joining.homes;
    const Hash256 device = joining.Join();
    joining.RequireAllSeeEachOther(device);

    // It moves while it can't reach the edge. The center sees where it is now, and the edge has that from the center.
    homes.Stop(At::Newcomer);
    homes.CutLink(At::Newcomer, At::Edge);
    homes.SetPort(At::Newcomer, 4999);
    homes.Launch(At::Newcomer);
    if (!joining.Becomes(
          [&]
          {
            const auto seen = joining.SeenAt(At::Center);
            const auto found = seen.find(device);
            return found != seen.end() && found->second == homes.AddressNow(At::Newcomer);
          },
          600 * SECOND))
    {
      homes.Fail("the center has not seen the device at its new address");
    }
    homes.Wait(120 * SECOND);
    homes.MendLink(At::Newcomer, At::Edge);
    joining.RequireAllSeeEachOther(device);
    homes.Stop(At::Center);
    const Hash256 signedThere = joining.AddANodeThatNeverRuns(At::Newcomer);
    joining.RequireEvent(At::Edge, signedThere, "the edge does not reach the device at its new address");
  }

  TEST_METHOD(DevicesThatNeverRunMakeNoDifferenceToThoseThatAreThere)
  {
    // The same household twice: once as it is, once with 32 nodes in its log that never run.
    std::array<std::uint64_t, 2> stepCounts{};
    for (const std::size_t absentCount : {std::size_t{0}, std::size_t{32}})
    {
      Joining joining;
      joining.StartWithOneAddress();
      const Hash256 device = joining.Join();
      Hash256 last{};
      for (std::size_t absent = 0; absent < absentCount; ++absent)
      {
        last = joining.AddANodeThatNeverRuns(At::Center);
      }
      if (absentCount != 0)
      {
        joining.RequireEvent(At::Newcomer, last, "the new device does not hold the whole log");
        joining.RequireEvent(At::Edge, last, "the edge does not hold the whole log");
      }
      joining.RequireAllSeeEachOther(device);
      // Until every wait for a device that is away is as long as it gets.
      joining.homes.Wait(std::uint64_t{20} * 60 * SECOND);
      stepCounts[absentCount == 0 ? 0 : 1] = joining.homes.StepsIn(std::uint64_t{20} * 60 * SECOND);
    }
    Logger::WriteMessage(std::format("steps in 20 minutes: {} with none away, {} with 32 away", stepCounts[0], stepCounts[1]).c_str());
    Assert::IsTrue(stepCounts[1] < stepCounts[0] + stepCounts[0] / 4,
                   L"devices that never run cost the others a quarter more work, or more");
  }

  TEST_METHOD(AJoinedMachineRunsTheDemonstratorsCallerWithWhatTheCenterGivesIt)
  {
    Joining joining;
    joining.StartAfterTheDemonstrator();
    Homes& homes = joining.homes;
    static_cast<void>(joining.Join());
    joining.RequireBothSync();
    homes.Stop(At::Center);
    Assert::IsTrue(homes.JoinedStepAt(At::Center, FixtureCore::JoinedStep::Grant), L"the center could not grant");
    homes.RemoveScreen(At::Center);
    homes.Launch(At::Center);
    homes.Wait(60 * SECOND); // the grant reaches the new device
    homes.Stop(At::Newcomer);
    Assert::IsTrue(homes.JoinedStepAt(At::Newcomer, FixtureCore::JoinedStep::StartCaller), L"the grant did not reach the new device");
    homes.RemoveScreen(At::Newcomer);
    homes.Launch(At::Newcomer);
    homes.RequireSaid(At::Newcomer, "program 1 ended with status 0", 200 * SECOND);
    Assert::IsTrue(!homes.LinesOf(At::Center, "ledger: posted 1, total 2").empty(), L"the center did not post the new device's entry");
  }

  TEST_METHOD(AJoinedMachineIsSuspendedLiftedAndRemovedByTheTwoMachineTestsSteps)
  {
    // The order of the second two-machine run (Design/Demonstrator.md), with the tool's steps alone. The ledger at the
    // center says what of the joined machine's work counts there.
    using Step = FixtureCore::IdentityStep;
    Joining joining;
    joining.StartAfterTheDemonstrator();
    Homes& homes = joining.homes;
    static_cast<void>(joining.Join());
    homes.Stop(At::Center);
    Assert::IsTrue(homes.JoinedStepAt(At::Center, FixtureCore::JoinedStep::Grant), L"the center could not grant");
    homes.RemoveScreen(At::Center);
    homes.Launch(At::Center);
    homes.Wait(60 * SECOND);
    homes.RemoveScreen(At::Newcomer);
    const auto write = [&homes]
    {
      homes.Stop(At::Newcomer);
      Assert::IsTrue(homes.JoinedStepAt(At::Newcomer, FixtureCore::JoinedStep::StartCaller), L"the caller could not be started");
      homes.Launch(At::Newcomer);
    };
    const auto take = [&homes](Step _step)
    {
      homes.Stop(At::Center);
      Assert::IsTrue(homes.IdentityStepAt(At::Center, _step), L"the step could not be left");
      homes.Launch(At::Center);
      homes.Wait(10 * SECOND);
      homes.Stop(At::Center);
      Assert::IsTrue(homes.IdentityStepAt(At::Center, Step::Check), L"the broker did not do what the tool left");
      homes.Launch(At::Center);
    };
    const auto hasPosted = [&homes](std::string_view _line) { return !homes.LinesOf(At::Center, _line).empty(); };
    // The person waits for the program's end, which comes when the center has the write for good.
    const auto writeToTheEnd = [&homes, &write](std::string_view _posted)
    {
      const std::size_t endedBefore = homes.LinesOf(At::Newcomer, "ended with status 0").size();
      write();
      Assert::IsTrue(homes.RunUntil([&] { return homes.LinesOf(At::Newcomer, "ended with status 0").size() > endedBefore; }, 200 * SECOND),
                     L"the joined machine's write did not arrive");
      homes.RequireSaid(At::Center, _posted, 30 * SECOND);
    };
    writeToTheEnd("ledger: posted 1, total 2");

    take(Step::Suspend);
    write();
    homes.RequireSaid(At::Newcomer, "caller: record: done, the tally is 3, the post is owed", 200 * SECOND);
    homes.Wait(60 * SECOND);
    Assert::IsFalse(hasPosted("total 3"), L"the center served a suspended device");

    take(Step::PrepareLift);
    take(Step::Submit);
    homes.RequireSaid(At::Newcomer, "starts again under a new working key", 200 * SECOND);
    homes.RequireSaid(At::Center, "ledger: posted 1, total 3", 200 * SECOND); // the post it still owed
    // The lift accepts nothing that was signed meanwhile, so the write itself is gone from the tally: 2 again, then 3.
    homes.RequireSaid(At::Newcomer, "caller: the object is synced, writes owed: 0", 200 * SECOND);
    writeToTheEnd("ledger: posted 1, total 4");

    take(Step::PrepareRemove);
    take(Step::Submit);
    write();
    // The center tells a removed device that it was removed (ADR-144), which is here before the caller records. A
    // removal ends what the device's apps were granted, so the device itself refuses the write: its capability is
    // revoked (detail 13).
    homes.RequireSaid(At::Newcomer, "This device was removed from your devices.", 200 * SECOND);
    homes.RequireSaid(At::Newcomer, "caller: record: needs checking (detail 13)", 200 * SECOND);
    homes.Wait(60 * SECOND);
    for (const At at : {At::Center, At::Newcomer})
    {
      homes.Stop(at);
    }
    for (const At at : {At::Center, At::Newcomer})
    {
      homes.Launch(at);
    }
    homes.Wait(120 * SECOND);
    Assert::IsFalse(hasPosted("total 5"), L"the center served a removed device");
  }

  TEST_METHOD(AnEmptyInstallationJoinsTheCenterByACodeAndSyncsBothWays)
  {
    Joining joining;
    joining.StartAfterTheDemonstrator();
    Homes& homes = joining.homes;
    const std::set<Hash256> held = homes.ChangesAt(At::Center);
    Assert::IsTrue(held.size() >= 2, L"the center held nothing to hand on");

    const Encoding::AdmittedKeys admitted = joining.TypeEverything();
    Assert::IsTrue(admitted.signingKeys == homes.MachineKeysOf(At::Newcomer), L"the center admits other keys than the machine's");
    // The code matched and the second number was typed, and that adds nothing: no root key has signed yet.
    homes.Wait(10 * SECOND);
    Assert::IsTrue(homes.KeyEventsAt(At::Newcomer).empty() && !joining.DeviceAt(At::Newcomer), L"it holds an identity before it was added");

    const Hash256 device = joining.Add(admitted);
    joining.RequireJoined(device);

    // From the center to the new device: every key event, and every change the center held.
    if (!joining.Becomes(
          [&]
          {
            const std::set<Hash256> there = homes.ChangesAt(At::Newcomer);
            return std::ranges::all_of(held, [&there](const Hash256& _change) { return there.contains(_change); });
          },
          300 * SECOND))
    {
      homes.Fail(std::format("the new device holds {} of the center's {} changes", homes.ChangesAt(At::Newcomer).size(), held.size()));
    }
    // From the new device to the center: the certificate of its working key, which it signed itself.
    if (!joining.Becomes(
          [&]
          {
            const std::set<Bytes> there = homes.CredentialsAt(At::Center);
            return std::ranges::all_of(homes.CredentialsAt(At::Newcomer), [&there](const Bytes& _held) { return there.contains(_held); });
          },
          300 * SECOND))
    {
      homes.Fail("the center does not hold the new device's certificate");
    }

    // The new device is a home device somebody sits at: after a restart it prepares an event that a root key signs,
    // which takes a view of the log that is fresh, and the center gets it.
    homes.Stop(At::Newcomer);
    homes.Launch(At::Newcomer);
    const Hash256 atTheNewDevice = joining.AddANodeThatNeverRuns(At::Newcomer);
    joining.RequireEvent(At::Center, atTheNewDevice, "what was signed at the new device after its restart did not reach the center");

    // And the other way after the center started again.
    homes.Stop(At::Center);
    homes.Launch(At::Center);
    const Hash256 atTheCenter = joining.AddANodeThatNeverRuns(At::Center);
    joining.RequireEvent(At::Newcomer, atTheCenter, "what was signed at the center after its restart did not reach the new device");
    Assert::IsTrue(homes.KeyEventsAt(At::Center) == homes.KeyEventsAt(At::Newcomer), L"the two devices hold different logs");
  }

  TEST_METHOD(AnEmptyInstallationOnTheSameNetworkJoinsWithNoAddressTyped)
  {
    // Every gate is the real one here: the new machine's asks the local network for the place the number names, the
    // center's answers, and the rest is the pairing as it was (ADR-153).
    Joining joining;
    joining.StartWithNoAddress(AddressOf(At::Center).portNumber);
    Homes& homes = joining.homes;
    const Encoding::AdmittedKeys admitted = joining.TypeEverything(false);
    Assert::IsTrue(admitted.signingKeys == homes.MachineKeysOf(At::Newcomer), L"the center admits other keys than the machine's");
    const Hash256 device = joining.Add(admitted);
    joining.RequireJoined(device);
    joining.RequireBothSync();
  }

  TEST_METHOD(AMachineOnAnotherNetworkOrAtAnotherPortNumberIsNotFoundAndJoinsByTheAddress)
  {
    Joining joining;
    Homes& homes = joining.homes;
    // The question goes to the port number the asking gate has itself, and no further than its own local network.
    for (const bool isOnAnotherNetwork : {false, true})
    {
      const std::uint16_t port = isOnAnotherNetwork ? AddressOf(At::Center).portNumber : AddressOf(At::Newcomer).portNumber;
      if (isOnAnotherNetwork)
      {
        homes.Stop(At::Center);
        homes.Stop(At::Newcomer);
        homes.SetLocalNetwork(At::Newcomer, 1);
      }
      joining.StartWithNoAddress(port);
      const std::size_t shownBefore = homes.LinesOf(At::Newcomer, CODE_LINE).size();
      const std::uint32_t number = joining.Pairing<Encoding::PairingIsOpen>(At::Center, Encoding::AskOpenPairing{}).number;
      static_cast<void>(joining.Pairing<Encoding::JoinBegun>(At::Newcomer, Encoding::AskJoinNear{.number = number}));
      homes.Wait(20 * SECOND);
      Assert::IsTrue(homes.LinesOf(At::Newcomer, CODE_LINE).size() == shownBefore, L"it found a device it could not hear");
      Assert::IsTrue(joining.Pairing<Encoding::JoinState>(At::Newcomer, Encoding::AskJoinState{}).stage == Encoding::JoinStage::Asking);
    }
    // The address still works, as before.
    homes.Stop(At::Center);
    homes.Stop(At::Newcomer);
    joining.Start();
    joining.RequireJoined(joining.Add(joining.TypeEverything()));
  }

  TEST_METHOD(TheHomeDevicesTellEachOtherTheLocksOfTheRecoveryKey)
  {
    // ADR-137: the center holds a lock for each root key. A machine that joins as a home device is told them, opens
    // the recovery key with a root key's secret, and locks anew for the other root key. The center is told that record.
    Joining joining;
    joining.Start();
    Homes& homes = joining.homes;
    const Hash256 device = joining.Add(joining.TypeEverything());
    joining.RequireJoined(device);
    const auto center = joining.DeviceAt(At::Center);
    Assert::IsTrue(center.has_value(), L"the center does not say which device it is");
    const Hash256 rootKeyOne = FixtureCore::RootKeyName(FIXTURE_SEED, FixtureCore::FixtureRootKey::One).value_or(Hash256{});
    const Hash256 rootKeyTwo = FixtureCore::RootKeyName(FIXTURE_SEED, FixtureCore::FixtureRootKey::Two).value_or(Hash256{});
    const auto secretOf = [](std::string_view _purpose)
    {
      const Hash256 secret = FixtureCore::FixtureSecret(FIXTURE_SEED, _purpose);
      return Bytes(secret.begin(), secret.end());
    };
    const auto shownAt = [&homes](At _at) { return homes.Done<Encoding::RecoveryKeyState>(_at, Encoding::AskRecoveryKeyState{}); };
    const auto isLockOf = [](const Encoding::RecoveryKeyState& _shown, const Hash256& _rootKey, const std::optional<Hash256>& _ofDevice)
    {
      return std::ranges::any_of(_shown.locks, [&](const Encoding::ShownLock& _lock)
                                 { return _lock.rootKey == _rootKey && _lock.ofDevice == _ofDevice; });
    };
    Assert::IsTrue(isLockOf(shownAt(At::Center), rootKeyOne, std::nullopt), L"the center holds no lock of its own for the first root key");
    const auto toldAt = [&homes](At _at, const Hash256& _teller) -> std::optional<Bytes>
    {
      const auto kept = homes.KeptAt(_at, Encoding::KEPT_TOLD_LOCKS);
      const auto told = kept ? Encoding::ReadToldLocks(*kept) : std::unexpected(Encoding::EncodingFault{});
      for (const Encoding::TellersLocks& teller : told ? told->tellers : std::vector<Encoding::TellersLocks>{})
      {
        if (teller.device == _teller)
        {
          return teller.record;
        }
      }
      return std::nullopt;
    };

    // The new device is told the center's record, and shows the lock under the center's name. It is not its own.
    if (!joining.Becomes([&] { return isLockOf(shownAt(At::Newcomer), rootKeyOne, center->device); }, 300 * SECOND))
    {
      homes.Fail("the new home device was not told the center's locks");
    }
    Assert::IsFalse(shownAt(At::Newcomer).isOpen);
    Assert::IsFalse(homes.KeptAt(At::Newcomer, Encoding::KEPT_RECOVERY_KEY_LOCKS).has_value(), L"a lock it was told is its own");

    // Another root key's secret opens nothing. The right one does, and the lock is then the device's own.
    Encoding::AskUnlockRecoveryKey unlock{
      .rootKey = rootKeyOne, .kind = Encoding::LockSecretKind::StandIn, .secret = secretOf(FixtureCore::LOCK_SECRET_OF_ROOT_KEY_TWO)};
    if (homes.Ask(At::Newcomer, unlock).outcome == PCode::Outcome::Done)
    {
      homes.Fail("the secret of the other root key opened the lock");
    }
    unlock.secret = secretOf(FixtureCore::LOCK_SECRET_OF_ROOT_KEY_ONE);
    if (!homes.Done<Encoding::RecoveryKeyState>(At::Newcomer, unlock).isOpen)
    {
      homes.Fail("the recovery key did not open at a device that was told the locks");
    }
    Assert::IsTrue(isLockOf(shownAt(At::Newcomer), rootKeyOne, std::nullopt), L"the lock that opened is not the device's own");

    // The person locks anew for the second root key at the new device, with a new salt. The center is told the record
    // the new device then holds, whole and under the new device's name.
    const Hash256 salt = FixtureCore::FixtureSecret(FIXTURE_SEED, "the salt of a lock made in a test");
    const Encoding::AskLockRecoveryKey lock{.rootKey = rootKeyTwo,
                                            .kind = Encoding::LockSecretKind::StandIn,
                                            .salt = salt,
                                            .secret = secretOf(FixtureCore::LOCK_SECRET_OF_ROOT_KEY_TWO)};
    const Encoding::RecoveryKeyState locked = homes.Done<Encoding::RecoveryKeyState>(At::Newcomer, lock);
    Assert::IsTrue(std::ranges::any_of(locked.locks, [&](const Encoding::ShownLock& _lock)
                                       { return _lock.rootKey == rootKeyTwo && _lock.salt == salt && !_lock.ofDevice; }),
                   L"the new device made no lock for the second root key");
    if (!joining.Becomes(
          [&]
          {
            const auto own = homes.KeptAt(At::Newcomer, Encoding::KEPT_RECOVERY_KEY_LOCKS);
            return own.has_value() && toldAt(At::Center, device) == own;
          },
          300 * SECOND))
    {
      homes.Fail("the center was not told the lock that the new device made");
    }
    // A device shows its own lock for a root key, and not another device's beside it.
    Assert::IsFalse(isLockOf(shownAt(At::Center), rootKeyTwo, device), L"the center shows another device's lock beside its own");

    // Both keep what they hold over a restart, closed.
    for (const At at : {At::Center, At::Newcomer})
    {
      homes.Stop(at);
      homes.Launch(at);
      const Encoding::RecoveryKeyState shown = shownAt(at);
      Assert::IsFalse(shown.isOpen, L"the recovery key is open after a restart");
      Assert::IsTrue(isLockOf(shown, rootKeyOne, std::nullopt) && isLockOf(shown, rootKeyTwo, std::nullopt),
                     L"a device lost a lock of its own over a restart");
    }
  }

  TEST_METHOD(APowerCutWhileItAdoptsLeavesAMachineThatIsNobodysOrADevice)
  {
    // The log is longer than one commit of the store holds, so the new machine keeps it in parts, and its keys as a
    // device's with the last. The power goes at three moments of that.
    enum class CutWhen : std::uint8_t
    {
      TheFirstPartIsKept,
      TheKeysAreKept,
      ItHasSaidSo
    };
    for (const CutWhen when : {CutWhen::TheFirstPartIsKept, CutWhen::TheKeysAreKept, CutWhen::ItHasSaidSo})
    {
      Joining joining;
      joining.Start();
      Homes& homes = joining.homes;
      for (std::uint64_t count = 0; count <= BrokerCore::COMMIT_PART_EVENTS_MAX; ++count)
      {
        // An event that changes nothing here: no floor is lowered by a time that far ahead.
        static_cast<void>(joining.SignAt(At::Center, Encoding::LowerTimeFloor{(FAR_AHEAD_SECONDS + count) * (SECOND / NANOSECOND)}));
      }
      const Hash256 device = joining.Add(joining.TypeEverything());
      const bool wasReached = homes.RunUntil(
        [&]
        {
          switch (when)
          {
          case CutWhen::TheFirstPartIsKept:
            return !homes.KeyEventsAt(At::Newcomer).empty();
          case CutWhen::TheKeysAreKept:
            return homes.KeptAt(At::Newcomer, Encoding::KEPT_DEVICE_KEYS).has_value();
          case CutWhen::ItHasSaidSo:
            break;
          }
          return homes.HasSaid(At::Newcomer, IS_A_DEVICE_NOW);
        },
        120 * SECOND);
      if (!wasReached)
      {
        homes.Fail("the new machine did not get as far as the power cut was meant for");
      }
      const std::size_t eventCount = homes.KeyEventsAt(At::Newcomer).size();
      const std::size_t nobodysBefore = homes.LinesOf(At::Newcomer, NO_DEVICE_YET).size();
      const std::size_t devicesBefore = homes.LinesOf(At::Newcomer, BROKER_IS_READY).size();
      homes.CutPower(At::Newcomer);
      homes.Launch(At::Newcomer);
      if (!homes.RunUntil(
            [&]
            {
              return homes.LinesOf(At::Newcomer, NO_DEVICE_YET).size() > nobodysBefore ||
                     homes.LinesOf(At::Newcomer, BROKER_IS_READY).size() > devicesBefore;
            },
            120 * SECOND))
      {
        homes.Fail("after the power cut the new machine's broker did not start");
      }
      const bool isDevice = joining.DeviceAt(At::Newcomer).has_value();
      Logger::WriteMessage(std::format("cut when {}: {} key events were kept, and it started as {}\n", static_cast<unsigned>(when),
                                       eventCount, isDevice ? "a device" : "nobody's machine")
                             .c_str());
      if (isDevice)
      {
        Assert::IsTrue(homes.LinesOf(At::Newcomer, BROKER_IS_READY).size() > devicesBefore,
                       L"it holds a device's keys and started as nobody's");
      }
      else
      {
        // Nobody's machine, with the keys it had: it serves nothing, and what it kept of the log makes it no device.
        Assert::IsTrue(homes.LinesOf(At::Newcomer, NO_DEVICE_YET).size() > nobodysBefore,
                       L"it holds no device's keys and started as a device");
        Assert::IsTrue(homes.KeptAt(At::Newcomer, Encoding::KEPT_MACHINE_KEYS).has_value(), L"it lost the keys it is known by");
        // The root key has signed for those keys already. The person types again, and it goes on from what it kept.
        const std::size_t readyBefore = homes.LinesOf(At::Newcomer, BROKER_IS_READY).size();
        static_cast<void>(joining.TypeEverything());
        if (!homes.RunUntil([&] { return homes.LinesOf(At::Newcomer, BROKER_IS_READY).size() > readyBefore; }, 120 * SECOND))
        {
          homes.Fail("the second try did not make the machine a device");
        }
      }
      joining.RequireIsTheDevice(device);
      joining.RequireBothSync();
    }
  }
};

} // namespace Neuron::SystemTests
