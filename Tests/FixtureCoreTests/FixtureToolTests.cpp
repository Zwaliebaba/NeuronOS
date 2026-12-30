// Tests/FixtureCoreTests/FixtureToolTests.cpp
//
// The command line, and the writing of an installation's store, on the simulated platform (ADR-045).
#include "pch.h"
#include "Crypto/HashKind.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/StoreRecord.h"
#include "Tests/FixtureCoreTests/FixtureWorld.h"
#include "Tools/FixtureCore/FixtureOptions.h"
#include "Tools/FixtureCore/InstallationWriter.h"
#include "Tools/FixtureCore/OwnerBox.h"
#include "Tools/SimulatedPlatform/Choices.h"
#include "Tools/SimulatedPlatform/Simulation.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::FixtureCoreTests
{

namespace
{

constexpr std::uint64_t TIMEOUT_NANOSECONDS = 30'000'000'000;
constexpr std::string_view INSTALLATION = "center";

/// A process as a person starts it, driven by hand, with the installation open.
Platform::Port& StartTool(SimulatedPlatform::Simulation& _simulation, SimulatedPlatform::MachineNumber _machine)
{
  Platform::Port& port = _simulation.PortOf(_simulation.Launch(_machine, "Fixture", ""));
  Assert::IsTrue(port.OpenInstallation({reinterpret_cast<const std::uint8_t*>(INSTALLATION.data()), INSTALLATION.size()}).has_value());
  return port;
}

} // namespace

TEST_CLASS(FixtureToolTests)
{
public:
  TEST_METHOD(TheRecordsAreInTheStoreAndASecondRunIsRefused)
  {
    SimulatedPlatform::SeededChoices choices(7);
    SimulatedPlatform::Simulation simulation(choices);
    const Platform::UdpAddress address = Platform::Ipv4Address({192, 0, 2, 1}, 1);
    const auto machine = simulation.AddMachine({&address, 1});
    simulation.AddInstallation(machine, INSTALLATION);
    simulation.AddProgram("Fixture", {});
    const World world;
    const auto state = world.Build();

    Assert::IsTrue(FixtureCore::WriteStore(StartTool(simulation, machine), state.centerRecords, TIMEOUT_NANOSECONDS).has_value());
    Assert::IsTrue(simulation.StoreRecords(machine, INSTALLATION, Encoding::OBJECT_STORE_NAME) == state.centerRecords);

    // The first process still runs; its store is closed, so a second may open it.
    const auto again = FixtureCore::WriteStore(StartTool(simulation, machine), state.centerRecords, TIMEOUT_NANOSECONDS);
    Assert::IsTrue(!again && again.error() == FixtureCore::FixtureFault::StoreNotEmpty);
    Assert::IsTrue(simulation.StoreRecords(machine, INSTALLATION, Encoding::OBJECT_STORE_NAME) == state.centerRecords);
  }

  TEST_METHOD(RequestsAreLeftForTheBrokerAndNumberedOn)
  {
    SimulatedPlatform::SeededChoices choices(7);
    SimulatedPlatform::Simulation simulation(choices);
    const Platform::UdpAddress address = Platform::Ipv4Address({192, 0, 2, 1}, 1);
    const auto machine = simulation.AddMachine({&address, 1});
    simulation.AddInstallation(machine, INSTALLATION);
    simulation.AddProgram("Fixture", {});
    const World world;
    const auto state = world.Build();
    Assert::IsTrue(FixtureCore::WriteStore(StartTool(simulation, machine), state.centerRecords, TIMEOUT_NANOSECONDS).has_value());

    // Nothing was ever left, and nothing is added by looking.
    const std::vector<std::vector<std::uint8_t>> none;
    const auto empty = FixtureCore::ExchangeOwnerBoxes(StartTool(simulation, machine), none, TIMEOUT_NANOSECONDS);
    Assert::IsTrue(empty.has_value() && empty->lastNumber == 0 && empty->outbox == Encoding::OwnerOutbox{});
    Assert::IsTrue(simulation.StoreRecords(machine, INSTALLATION, Encoding::OBJECT_STORE_NAME) == state.centerRecords);

    const std::vector<std::vector<std::uint8_t>> two{{1, 2}, {3}};
    const auto first = FixtureCore::ExchangeOwnerBoxes(StartTool(simulation, machine), two, TIMEOUT_NANOSECONDS);
    Assert::IsTrue(first.has_value() && first->firstNumber == 1 && first->lastNumber == 2);
    const auto records = simulation.StoreRecords(machine, INSTALLATION, Encoding::OBJECT_STORE_NAME);
    Assert::AreEqual(state.centerRecords.size() + 1, records.size());
    const auto lastRecord = Encoding::ReadStoreRecord(records.back());
    const auto& commit = std::get<Encoding::StoreCommit>(*lastRecord);
    const auto& kept = std::get<Encoding::KeptValueEntry>(commit.entries.front());
    Assert::IsTrue(kept.service == Encoding::KeepingService::Broker && kept.name == Encoding::KEPT_OWNER_INBOX);
    const Encoding::OwnerInbox expected{.requests = {{.number = 1, .record = {1, 2}}, {.number = 2, .record = {3}}}};
    Assert::IsTrue(kept.value == Encoding::WriteOwnerInbox(expected).value());

    // The next ones are numbered on, also where the broker has answered nothing yet.
    const std::vector<std::vector<std::uint8_t>> one{{4}};
    const auto second = FixtureCore::ExchangeOwnerBoxes(StartTool(simulation, machine), one, TIMEOUT_NANOSECONDS);
    Assert::IsTrue(second.has_value() && second->firstNumber == 3 && second->lastNumber == 3);
  }

  TEST_METHOD(AFixturesRootKeySignsAnEvent)
  {
    const World world;
    const auto state = world.Build();
    const auto one = FixtureCore::RootKeyName(1, FixtureCore::FixtureRootKey::One);
    const auto two = FixtureCore::RootKeyName(1, FixtureCore::FixtureRootKey::Two);
    Assert::IsTrue(one.has_value() && two.has_value() && *one != *two);
    // They are the root keys the fixture's inception names.
    bool isFound = false;
    for (const std::vector<std::uint8_t>& record : state.centerRecords)
    {
      const auto read = Encoding::ReadStoreRecord(record);
      const auto* commit = read ? std::get_if<Encoding::StoreCommit>(&*read) : nullptr;
      const auto* entry = commit != nullptr ? std::get_if<Encoding::KeyEventEntry>(&commit->entries.front()) : nullptr;
      const auto event = entry != nullptr ? Encoding::ReadKeyEvent(entry->event) : std::unexpected(Encoding::EncodingFault::Truncated);
      if (const auto* inception = event ? std::get_if<Encoding::Inception>(&event->body) : nullptr)
      {
        const Crypto::Hash256 first = *Encoding::NameOf(inception->rootKeys[0]);
        const Crypto::Hash256 second = *Encoding::NameOf(inception->rootKeys[1]);
        isFound = (first == *one && second == *two) || (first == *two && second == *one);
      }
    }
    Assert::IsTrue(isFound);
    const std::vector<std::uint8_t> event{1, 2, 3};
    const auto signedEvent = FixtureCore::SignWithRootKey(1, FixtureCore::FixtureRootKey::One, event);
    Assert::IsTrue(signedEvent.has_value() && signedEvent->record == event);
    const auto signatures = Encoding::ReadSignatureRecord(signedEvent->signatures);
    Assert::IsTrue(signatures.has_value() && signatures->subject == Crypto::HashOf(Crypto::HashKind::KeyEvent, event));
    Assert::IsTrue(signatures->groups.size() == 1 && signatures->groups[0].keyGroup == *one);
  }

  TEST_METHOD(AStoreThatFailsIsReported)
  {
    SimulatedPlatform::SeededChoices choices(7);
    SimulatedPlatform::Simulation simulation(choices);
    const Platform::UdpAddress address = Platform::Ipv4Address({192, 0, 2, 1}, 1);
    const auto machine = simulation.AddMachine({&address, 1});
    simulation.AddInstallation(machine, INSTALLATION);
    simulation.AddProgram("Fixture", {});
    simulation.FailStore(machine, INSTALLATION, Encoding::OBJECT_STORE_NAME, Platform::PortFault::Failed);
    const World world;
    const auto written = FixtureCore::WriteStore(StartTool(simulation, machine), world.Build().centerRecords, TIMEOUT_NANOSECONDS);
    Assert::IsTrue(!written && written.error() == FixtureCore::FixtureFault::StoreNotWritten);
  }

  TEST_METHOD(TheCommandLineIsReadOrRefused)
  {
    const auto options =
      FixtureCore::ReadFixtureOptions(R"(--seed 1 --center "C:\a b\center" --edge edge --merge m.ncc --central c.ncc --time 1800000000)");
    Assert::IsTrue(options.has_value() && options->seed == 1 && options->centerFolder == R"(C:\a b\center)" &&
                   options->callerComponent.empty() && options->issuedAtSeconds == ISSUED_AT_SECONDS);
    for (const std::string_view line : {"--seed 1 --center a --edge b --merge m",                         // no central component
                                        "--center a --edge b --merge m --central c",                      // no seed
                                        "--seed x --center a --edge b --merge m --central c",             // not a number
                                        "--seed 1 --center a --edge a --merge m --central c",             // one folder for both
                                        "--seed 1 --seed 2 --center a --edge b --merge m --central c",    // twice
                                        "--seed 1 --center a --edge b --merge m --central c --time 0",    // no time
                                        "--seed 1 --center \"a --edge b --merge m --central c",           // a quote that is not closed
                                        "--seed 1 --center a --edge b --merge m --central c --other d",   // unknown
                                        "--seed 1 --center a --edge b --merge m --central c --both-ways", // no caller
                                        "--seed 1 --center a --edge b --merge m --central c --center-pin 12345", // too short for a PIN
                                        "--seed 1 --center a --alone --merge m --central c --both-home",         // one machine
                                        "--seed 1 --center a --edge b --merge m --central c --both-home --both-home"}) // twice
    {
      Assert::IsFalse(FixtureCore::ReadFixtureOptions(line).has_value());
    }
    const auto both = FixtureCore::ReadFixtureOptions("--seed 1 --center a --edge b --merge m --central c --caller d --both-ways");
    Assert::IsTrue(both.has_value() && both->isBothWays && !both->isBothHome && !options->isBothWays);
    const auto home = FixtureCore::ReadFixtureOptions("--seed 1 --center a --edge b --merge m --central c --both-home");
    Assert::IsTrue(home.has_value() && home->isBothHome && !home->isBothWays);
    const auto locked = FixtureCore::ReadFixtureOptions("--seed 1 --center a --edge b --merge m --central c --center-pin 482913");
    Assert::IsTrue(locked.has_value() && locked->centerPin == "482913" && options->centerPin.empty());
  }

  TEST_METHOD(TheTwoMachineTestsCommandLinesAreReadOrRefused)
  {
    constexpr std::string_view NODES = " --backup 00000000000000000000ffffc0a80114:4300 --checkpoint 00000000000000000000ffffc0a80114:4400";
    const std::string recover = "--stand-in recover --installation a --seed 1" + std::string(NODES);
    const std::string named = recover + " --identity-name " + std::string(62, '0') + "2a";
    const auto options = FixtureCore::ReadStandInOptions(named);
    Assert::IsTrue(options.has_value() && options->role == FixtureCore::StandInRole::Recover && options->identity &&
                   options->identity->back() == 0x2A && options->backupAddress && options->backupAddress->portNumber == 4300);
    Assert::IsTrue(FixtureCore::ReadStandInOptions("--stand-in backup-node --installation a --seed 1 --serves b").has_value());
    Assert::IsTrue(FixtureCore::ReadStandInOptions("--stand-in center --installation a --seed 1" + std::string(NODES)).has_value());
    Assert::IsTrue(FixtureCore::ReadStandInOptions("--identity lift --installation a --seed 1").has_value());
    Assert::IsTrue(FixtureCore::ReadStandInOptions("--joined takeover --installation a --merge m --caller c").has_value());
    const auto asked = FixtureCore::ReadStandInOptions("--name-of a");
    Assert::IsTrue(asked.has_value() && asked->isNameAsked && asked->installationFolder == "a");
    const auto versions = FixtureCore::ReadStandInOptions("--versions a");
    Assert::IsTrue(versions.has_value() && versions->areVersionsAsked && !versions->isNameAsked && versions->installationFolder == "a");
    for (const std::string& line : {recover,                                                             // whose identity
                                    named + "0",                                                         // a digit too many
                                    std::string("--stand-in checkpoint-node --installation a --seed 1"), // whom it serves
                                    std::string("--stand-in backup-node --installation a --serves b"),   // no seed
                                    std::string("--identity lift --installation a"),                     // no seed
                                    std::string("--joined takeover --installation a --merge m"),         // no caller
                                    std::string("--name-of a --changes b"),                              // two folders
                                    std::string("--versions a --serves b --name-of c"),                  // two questions
                                    std::string("--identity check --joined grant --installation a --seed 1 --merge m --caller c")})
    {
      Assert::IsFalse(FixtureCore::ReadStandInOptions(line).has_value());
      Assert::IsTrue(FixtureCore::IsStandInCommandLine(line));
    }
  }
};

} // namespace Neuron::FixtureCoreTests
