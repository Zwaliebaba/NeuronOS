// Tests/AppPackageTests/PackageTransferTests.cpp
//
// A package on its way through a channel (ADR-142), and what somebody can send who means no good.
#include "pch.h"

#include "AppPackage/PackageTransfer.h"
#include "CoreLibrary/LittleEndian.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::AppPackageTests
{

namespace
{

using AppPackage::PACKAGE_BYTES_MAX;
using AppPackage::PACKAGE_PIECE_BYTES;
using AppPackage::PackageReceiver;
using AppPackage::TransferState;

[[nodiscard]] std::array<std::uint8_t, AppPackage::PACKAGE_SIZE_BYTES> Size(std::uint64_t _sizeBytes)
{
  std::array<std::uint8_t, AppPackage::PACKAGE_SIZE_BYTES> size{};
  CoreLibrary::StoreLe64(size.data(), _sizeBytes);
  return size;
}

void Expect(TransferState _expected, TransferState _actual)
{
  Assert::AreEqual(static_cast<int>(_expected), static_cast<int>(_actual));
}

} // namespace

TEST_CLASS(PackageTransferTests)
{
public:
  TEST_METHOD(APackageOfAnySizeComesThroughAChannelThatFillsUp)
  {
    for (const std::size_t sizeBytes :
         {std::size_t{1}, PACKAGE_PIECE_BYTES - 1, PACKAGE_PIECE_BYTES, PACKAGE_PIECE_BYTES + 1, std::size_t{20} * 1024 * 1024})
    {
      SimulatedPlatform::SeededChoices choices(sizeBytes);
      SimulatedPlatform::Simulation simulation(choices);
      simulation.AddProgram("ByHand", {});
      const std::array addresses{Platform::Ipv4Address({10, 0, 0, 1}, 0)};
      const auto machine = simulation.AddMachine(addresses);
      Platform::Port& port = simulation.PortOf(simulation.Launch(machine, "ByHand", ""));
      const auto pair = port.CreateChannelPair();
      Assert::IsTrue(pair.has_value());

      std::vector<std::uint8_t> bytes(sizeBytes);
      for (std::size_t index = 0; index < sizeBytes; ++index)
      {
        bytes[index] = static_cast<std::uint8_t>(index * 7u + index / 251u);
      }
      AppPackage::PackageSender sender(bytes);
      TransferState sent = sender.Send(port, pair->first);
      PackageReceiver receiver;
      TransferState received = TransferState::Under;
      while (received == TransferState::Under)
      {
        const Platform::Event event = port.Wait(port.MonotonicNanoseconds() + 1'000'000'000);
        Assert::IsFalse(std::holds_alternative<Platform::TimedOut>(event), L"the package does not go on");
        if (const auto* message = std::get_if<Platform::MessageArrived>(&event))
        {
          received = receiver.Take(message->bytes);
        }
        else if (std::holds_alternative<Platform::ChannelWritable>(event))
        {
          sent = sender.Send(port, pair->first);
        }
      }
      Expect(TransferState::Whole, received);
      Expect(TransferState::Whole, sent);
      Assert::IsTrue(receiver.TakeBytes() == bytes);
    }
  }

  TEST_METHOD(ASizeThatCanNotBeIsRefusedAtOnce)
  {
    for (const auto& [size, expected] :
         {std::pair{std::uint64_t{0}, TransferState::Broken}, std::pair{std::uint64_t{PACKAGE_BYTES_MAX}, TransferState::Under},
          std::pair{std::uint64_t{PACKAGE_BYTES_MAX} + 1, TransferState::TooLarge}, std::pair{UINT64_MAX, TransferState::TooLarge}})
    {
      PackageReceiver receiver;
      Expect(expected, receiver.Take(Size(size)));
      if (expected != TransferState::Under)
      {
        Expect(TransferState::Broken, receiver.Take(Size(1)));
      }
    }
    for (const std::size_t length : {std::size_t{0}, std::size_t{7}, std::size_t{9}})
    {
      PackageReceiver receiver;
      Expect(TransferState::Broken, receiver.Take(std::vector<std::uint8_t>(length, 1)));
    }
  }

  TEST_METHOD(APieceHasTheOneLengthItCanHave)
  {
    constexpr std::size_t SIZE = PACKAGE_PIECE_BYTES + 10;
    const std::vector<std::uint8_t> room(PACKAGE_PIECE_BYTES + 1);
    // Empty pieces and small ones would let somebody send without end.
    for (const std::size_t length : {std::size_t{0}, std::size_t{1}, PACKAGE_PIECE_BYTES - 1, PACKAGE_PIECE_BYTES + 1})
    {
      PackageReceiver receiver;
      Expect(TransferState::Under, receiver.Take(Size(SIZE)));
      Expect(TransferState::Broken, receiver.Take(std::span(room).first(length)));
      Expect(TransferState::Broken, receiver.Take(std::span(room).first(PACKAGE_PIECE_BYTES)));
    }
    PackageReceiver receiver;
    Expect(TransferState::Under, receiver.Take(Size(SIZE)));
    Expect(TransferState::Under, receiver.Take(std::span(room).first(PACKAGE_PIECE_BYTES)));
    Expect(TransferState::Whole, receiver.Take(std::span(room).first(10)));
    Expect(TransferState::Broken, receiver.Take(std::span(room).first(1)));
    Assert::AreEqual(SIZE, receiver.TakeBytes().size());
  }
};

} // namespace Neuron::AppPackageTests
