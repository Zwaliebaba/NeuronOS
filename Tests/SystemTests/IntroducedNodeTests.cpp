// Tests/SystemTests/IntroducedNodeTests.cpp
//
// A storage node and a device are introduced by an address and short numbers (ADR-131), with whole installations: the
// demonstrator's center, two machines that are nobody's device and become its nodes, and a third such machine at an
// address the person typed by mistake. Every object store, gate and broker runs as its own main runs it, and the person
// is asked through the stand-in for the screen, as in RecoveryTests.cpp.
#include "pch.h"
#include "Tests/SystemTests/Homes.h"

#include "BrokerCore/Pairing.h"
#include "Encoding/BackupBook.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/ServedMachines.h"
#include "Encoding/ServiceAnswer.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SystemTests
{
namespace
{

constexpr std::uint64_t ROOM_BYTES = std::uint64_t{64} << 20u;

/// The demonstrator has run, the center has a screen, and three machines that are nobody's device are up.
struct Introducing
{
  Homes homes{1};

  void Start()
  {
    for (const At machine : {At::BackupNode, At::CheckpointNode, At::Newcomer})
    {
      homes.Launch(machine);
      homes.RequireSaid(machine, "no device of anyone's yet", 60 * SECOND);
    }
    homes.Launch(At::Center);
    homes.Launch(At::Edge);
    homes.RequireSaid(At::Edge, "program 1 ended with status 0", 200 * SECOND);
    homes.Stop(At::Center);
    homes.PutScreen(At::Center);
    homes.Launch(At::Center);
  }

  /// At the center: asks the machine at that address, and asks again until it shows a code or has ended.
  [[nodiscard]] Encoding::NodeAsked Ask(At _address, std::uint32_t _number, Encoding::NodeRole _use)
  {
    const Encoding::AskIntroduceNode asking{.address = AddressOf(_address), .number = _number, .use = _use};
    Encoding::NodeAsked asked = homes.Done<Encoding::NodeAsked>(At::Center, asking);
    for (int attempt = 0; attempt < 700 && asked.stage == Encoding::NodeAskStage::Asking; ++attempt)
    {
      homes.Wait(SECOND / 2);
      asked = homes.Done<Encoding::NodeAsked>(At::Center, asking);
    }
    return asked;
  }
  /// At the node: the code, until what the device opened has arrived.
  [[nodiscard]] Encoding::IntroductionCodeTyped Type(At _node, std::uint32_t _code, std::optional<std::uint64_t> _room)
  {
    const Encoding::AskTypeIntroductionCode typing{.code = _code, .roomBytes = _room};
    auto typed = homes.Done<Encoding::IntroductionCodeTyped>(_node, typing);
    for (int attempt = 0; attempt < 40 && typed.verdict == Encoding::IntroductionVerdict::Waiting; ++attempt)
    {
      homes.Wait(SECOND / 2);
      typed = homes.Done<Encoding::IntroductionCodeTyped>(_node, typing);
    }
    return typed;
  }
  /// Everything the two people do, for one node.
  void Introduce(At _node, Encoding::NodeRole _use)
  {
    const std::uint32_t number = homes.Done<Encoding::IntroductionIsOpen>(_node, Encoding::AskOpenIntroduction{}).number;
    const Encoding::NodeAsked asked = Ask(_node, number, _use);
    if (asked.stage != Encoding::NodeAskStage::CodeShown)
    {
      homes.Fail(std::format("the center showed no code: stage {}, detail {}", static_cast<unsigned>(asked.stage), asked.detail));
    }
    const auto shown = Type(_node, asked.code, std::nullopt);
    Assert::IsTrue(shown.verdict == Encoding::IntroductionVerdict::Matches && shown.asked.has_value(), L"the code did not match");
    const Encoding::IntroducedDevice device = shown.asked.value_or(Encoding::IntroducedDevice{});
    Assert::IsTrue(device.keys == homes.DeviceKeysOf(At::Center), L"the node shows other keys than the center's");
    Assert::IsTrue(device.identity == Fixture().names.identity && device.use == _use);
    const auto kept = Type(_node, asked.code, ROOM_BYTES);
    Assert::IsTrue(kept.confirmation.has_value(), L"the node showed no second number");
    Assert::IsTrue(homes.Done<Encoding::NodeConfirmed>(At::Center, Encoding::AskConfirmNode{kept.confirmation.value_or(0)}).verdict ==
                   Encoding::NodeConfirmation::Added);
  }
};

} // namespace

TEST_CLASS(IntroducedNodeTests)
{
public:
  TEST_METHOD(TheCenterAndTwoNodesAreIntroducedAndTheBackupGoesThere)
  {
    Introducing introducing;
    introducing.Start();
    Homes& homes = introducing.homes;
    introducing.Introduce(At::BackupNode, Encoding::NodeRole::Backup);
    introducing.Introduce(At::CheckpointNode, Encoding::NodeRole::Checkpoint);

    // Each side holds what whole keys and a typed address would have given it.
    const auto book = homes.Done<Encoding::BackupState>(At::Center, Encoding::AskBackupState{}).nodes;
    Assert::AreEqual(std::size_t{2}, book.size());
    for (const At node : {At::BackupNode, At::CheckpointNode})
    {
      const bool isBackup = node == At::BackupNode;
      const Encoding::NamedNode named{.keys = homes.MachineKeysOf(node),
                                      .address = AddressOf(node),
                                      .role = isBackup ? Encoding::NodeRole::Backup : Encoding::NodeRole::Checkpoint};
      Assert::IsTrue(std::ranges::find(book, named) != book.end(), L"the center's book does not name the node as it is");
      const auto served = homes.Done<Encoding::ServedListed>(node, Encoding::AskServed{}).served.machines;
      Assert::IsTrue(served == std::vector{Encoding::ServedMachine{.keys = homes.DeviceKeysOf(At::Center),
                                                                   .holding = Fixture().names.identity,
                                                                   .right = isBackup ? Encoding::MachineRight::Store
                                                                                     : Encoding::MachineRight::Checkpoint,
                                                                   .roomBytes = ROOM_BYTES,
                                                                   .untilNanoseconds = 0}},
                     L"the node's list does not name the center as it asked");
    }

    // And the backup goes there, as to nodes that were named by their keys.
    static_cast<void>(homes.Ask(At::Center, Encoding::AskBackUpNow{}));
    Encoding::BackupState state = homes.Done<Encoding::BackupState>(At::Center, Encoding::AskBackupState{});
    for (int attempt = 0; attempt < 600 && state.doneGeneration == 0 && state.trouble == Encoding::BackupTrouble::None; ++attempt)
    {
      homes.Wait(SECOND / 2);
      state = homes.Done<Encoding::BackupState>(At::Center, Encoding::AskBackupState{});
    }
    if (state.doneGeneration == 0)
    {
      homes.Fail(
        std::format("the center did not back up to the nodes it was introduced to: trouble {}", static_cast<unsigned>(state.trouble)));
    }

    // After a restart of each, both still know the other.
    homes.Stop(At::BackupNode);
    homes.Launch(At::BackupNode);
    Assert::AreEqual(std::size_t{1}, homes.Done<Encoding::ServedListed>(At::BackupNode, Encoding::AskServed{}).served.machines.size());
    homes.Stop(At::Center);
    homes.Launch(At::Center);
    Assert::AreEqual(std::size_t{2}, homes.Done<Encoding::BackupState>(At::Center, Encoding::AskBackupState{}).nodes.size());
  }

  TEST_METHOD(AnotherMachineAtTheAddressLearnsAndGivesNothing)
  {
    // The person typed the address of a machine that is not the node. It has no introduction open, or one of its own
    // with another number: it answers nothing, the center shows no code, and nobody is on a list or in a book.
    Introducing introducing;
    introducing.Start();
    Homes& homes = introducing.homes;
    const std::uint32_t number = homes.Done<Encoding::IntroductionIsOpen>(At::BackupNode, Encoding::AskOpenIntroduction{}).number;
    std::uint32_t other = homes.Done<Encoding::IntroductionIsOpen>(At::Newcomer, Encoding::AskOpenIntroduction{}).number;
    for (int attempt = 0; attempt < 8 && other == number; ++attempt)
    {
      homes.Wait(BrokerCore::PAIRING_NANOSECONDS + SECOND);
      other = homes.Done<Encoding::IntroductionIsOpen>(At::Newcomer, Encoding::AskOpenIntroduction{}).number;
    }
    Assert::IsTrue(other != number);
    const Encoding::NodeAsked asked = introducing.Ask(At::Newcomer, number, Encoding::NodeRole::Backup);
    Assert::IsTrue(asked.stage == Encoding::NodeAskStage::Ended && asked.code == 0,
                   L"the center showed a code for a machine without the number");
    Assert::IsTrue(homes.Done<Encoding::NodeConfirmed>(At::Center, Encoding::AskConfirmNode{0}).verdict ==
                   Encoding::NodeConfirmation::Ended);
    Assert::IsTrue(homes.Done<Encoding::BackupState>(At::Center, Encoding::AskBackupState{}).nodes.empty());
    for (const At machine : {At::BackupNode, At::Newcomer})
    {
      Assert::IsTrue(homes.Done<Encoding::ServedListed>(machine, Encoding::AskServed{}).served.machines.empty());
    }
    // The node itself is still there for the right address, with a new number.
    introducing.Introduce(At::BackupNode, Encoding::NodeRole::Backup);
  }
};

} // namespace Neuron::SystemTests
