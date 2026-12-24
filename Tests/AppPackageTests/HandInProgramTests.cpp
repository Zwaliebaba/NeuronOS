// Tests/AppPackageTests/HandInProgramTests.cpp
//
// HandIn on the simulated platform (ADR-142), with the door in the test's own hands.
#include "pch.h"

#include "AppPackage/HandInProgram.h"
#include "Tests/AppPackageTests/Packages.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::AppPackageTests
{

namespace
{

using AppPackage::DoorWord;

constexpr std::string_view ASKED = "--installation home \"My apps\\Board.package\"";

/// One machine with an installation, whose launcher is the test, and HandIn beside it with one file to read.
class Desk
{
public:
  explicit Desk(std::optional<std::vector<std::uint8_t>> _file)
    : m_file(std::move(_file)),
      m_choices(1),
      m_simulation(m_choices)
  {
    m_simulation.AddProgram("ByHand", {});
    m_simulation.AddProgram("HandIn",
                            [this](Platform::Port& _port)
                            {
                              return std::make_unique<AppPackage::HandInProgram>(
                                _port,
                                [this](std::string_view _path) { return _path == "My apps\\Board.package" ? m_file : std::nullopt; });
                            });
    const std::array addresses{Platform::Ipv4Address({10, 0, 0, 1}, 0)};
    m_machine = m_simulation.AddMachine(addresses);
    m_simulation.AddInstallation(m_machine, "home");
    m_launcher = &m_simulation.PortOf(m_simulation.Launch(m_machine, "ByHand", ""));
    constexpr std::string_view HOME = "home";
    Assert::IsTrue(m_launcher->OpenInstallation({reinterpret_cast<const std::uint8_t*>(HOME.data()), HOME.size()}).has_value());
  }

  [[nodiscard]] Platform::Port& Launcher()
  {
    return *m_launcher;
  }
  void Start(std::string_view _line = ASKED)
  {
    m_handIn = m_simulation.Launch(m_machine, "HandIn", _line);
  }

  void ExpectEnd(std::uint32_t _status, std::string_view _words)
  {
    Assert::IsTrue(m_simulation.RunUntil([this] { return m_simulation.ExitStatus(m_handIn).has_value(); }, 10'000'000'000));
    Assert::AreEqual(_status, m_simulation.ExitStatus(m_handIn).value_or(UINT32_MAX));
    std::string said;
    for (const auto& line : m_simulation.ConsoleLines())
    {
      said += line.text + "\n";
    }
    Assert::IsTrue(said.contains(_words), std::wstring(said.begin(), said.end()).c_str());
  }

  /// Takes what comes through the door until it is whole.
  [[nodiscard]] std::vector<std::uint8_t> TakePackage()
  {
    AppPackage::PackageReceiver receiver;
    while (true)
    {
      const Platform::Event event = m_launcher->Wait(m_launcher->MonotonicNanoseconds() + 1'000'000'000);
      const auto* const message = std::get_if<Platform::MessageArrived>(&event);
      Assert::IsNotNull(message);
      const auto state = receiver.Take(message->bytes);
      if (state == AppPackage::TransferState::Whole)
      {
        return receiver.TakeBytes();
      }
      Assert::IsTrue(state == AppPackage::TransferState::Under);
    }
  }

private:
  std::optional<std::vector<std::uint8_t>> m_file;
  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  SimulatedPlatform::MachineNumber m_machine{};
  SimulatedPlatform::ProcessNumber m_handIn{};
  Platform::Port* m_launcher = nullptr;
};

} // namespace

TEST_CLASS(HandInProgramTests)
{
public:
  TEST_METHOD(APackageIsHandedOverWholeAndTheAnswerSaid)
  {
    const auto package = MakePackage(MakeApp());
    for (const auto& [word, status, words] :
         {std::tuple{DoorWord::Whole, AppPackage::HAND_IN_DONE, std::string_view("handed over")},
          std::tuple{DoorWord::WrongComponent, AppPackage::HAND_IN_REFUSED, std::string_view("not what the package says")},
          std::tuple{DoorWord::TooLate, AppPackage::HAND_IN_REFUSED, std::string_view("the door closed before")}})
    {
      Desk desk(package);
      const auto door = desk.Launcher().OpenDoor();
      Assert::IsTrue(door.has_value());
      desk.Start();
      Assert::IsTrue(desk.TakePackage() == package);
      Assert::IsTrue(desk.Launcher().Send(*door, std::array{static_cast<std::uint8_t>(word)}).has_value());
      desk.ExpectEnd(status, words);
    }
  }

  TEST_METHOD(WithoutADoorItSaysWhatToDo)
  {
    Desk desk(MakePackage(MakeApp()));
    desk.Start();
    desk.ExpectEnd(AppPackage::HAND_IN_NO_DOOR, "Press \"Bring in an app\"");
  }

  TEST_METHOD(ADamagedFileDoesNotUseUpTheDoor)
  {
    auto damaged = MakePackage(MakeApp());
    damaged.back() ^= 1u;
    Desk desk(damaged);
    Assert::IsTrue(desk.Launcher().OpenDoor().has_value());
    desk.Start();
    desk.ExpectEnd(AppPackage::HAND_IN_REFUSED, "not what the package says");
    Assert::IsTrue(desk.Launcher().EnterDoor().has_value());
  }

  TEST_METHOD(AnInstallationThatGoesAwayOrTalksNonsenseEndsIt)
  {
    const auto package = MakePackage(MakeApp());
    for (const bool talks : {false, true})
    {
      Desk desk(package);
      const auto door = desk.Launcher().OpenDoor();
      desk.Start();
      static_cast<void>(desk.TakePackage());
      if (talks)
      {
        Assert::IsTrue(desk.Launcher().Send(*door, std::array<std::uint8_t, 2>{1, 1}).has_value());
      }
      else
      {
        desk.Launcher().CloseChannel(*door);
      }
      desk.ExpectEnd(AppPackage::HAND_IN_CUT_SHORT, talks ? "does not know" : "without a word");
    }
  }

  TEST_METHOD(WhatItIsNotToldIsAskedFor)
  {
    for (const std::string_view line : {"", "--installation home", "Board.package", "--installation", "--installation home a b",
                                        "--installation home \"a", "--installation home --installation home a"})
    {
      Desk desk(std::nullopt);
      desk.Start(line);
      desk.ExpectEnd(AppPackage::HAND_IN_NOT_ASKED, "say which installation");
    }
    Desk noFile(std::nullopt);
    noFile.Start();
    noFile.ExpectEnd(AppPackage::HAND_IN_NOT_ASKED, "can't be read");
    Desk noFolder(std::nullopt);
    noFolder.Start("--installation away a");
    noFolder.ExpectEnd(AppPackage::HAND_IN_NOT_ASKED, "can't be opened");
  }
};

} // namespace Neuron::AppPackageTests
