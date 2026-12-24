// AppPackage/HandInProgram.cpp
#include "pch.h"
#include "AppPackage/HandInProgram.h"

#include "AppPackage/PackageFile.h"
#include "CoreLibrary/CommandLine.h"
#include "CoreLibrary/DigitGroups.h"
#include "Platform/PortFault.h"

#include <utility>
#include <variant>

namespace Neuron::AppPackage
{

namespace
{

constexpr std::size_t SHOWN_NUMBER_BYTES = 16; // as a question on the screen shows it (Views/ShownWorkspace.h, LongWords)

struct Asked
{
  std::string_view installation;
  std::string_view package;
};

[[nodiscard]] std::optional<Asked> ReadCommandLine(std::string_view _line) noexcept
{
  Asked asked;
  for (CoreLibrary::SkipSpaces(_line); !_line.empty(); CoreLibrary::SkipSpaces(_line))
  {
    std::string_view word;
    if (!CoreLibrary::TakeWord(_line, word) || word.empty())
    {
      return std::nullopt;
    }
    std::string_view* place = &asked.package;
    if (word == "--installation")
    {
      CoreLibrary::SkipSpaces(_line);
      if (_line.empty() || !CoreLibrary::TakeWord(_line, word) || word.empty())
      {
        return std::nullopt;
      }
      place = &asked.installation;
    }
    if (!place->empty())
    {
      return std::nullopt;
    }
    *place = word;
  }
  return asked.installation.empty() || asked.package.empty() ? std::nullopt : std::optional(asked);
}

/// What a person reads for a word that is not Whole.
[[nodiscard]] std::string_view LineFor(DoorWord _word) noexcept
{
  switch (_word)
  {
  case DoorWord::Whole:
  case DoorWord::NotAPackage:
    break;
  case DoorWord::TooLarge:
    return "the file is larger than a package may be, which is 64 MiB.";
  case DoorWord::ForLaterVersion:
    return "the package was made for a later version of NeuronCore.";
  case DoorWord::WrongSignature:
    return "the package names a maker who did not sign it.";
  case DoorWord::WrongComponent:
    return "a part of the package is not what the package says it is.";
  case DoorWord::TooLate:
    return "the door closed before the whole package was through.";
  }
  return "the file is not a package, or it is damaged.";
}

} // namespace

HandInProgram::HandInProgram(Platform::Port& _port, FileReader _readFile) noexcept
  : m_port(_port),
    m_readFile(std::move(_readFile))
{
}

Platform::NextTurn HandInProgram::Start() noexcept
{
  const std::span<const std::uint8_t> line = m_port.StartupBytes();
  const auto asked = ReadCommandLine({reinterpret_cast<const char*>(line.data()), line.size()});
  if (!asked)
  {
    return End(HAND_IN_NOT_ASKED, "say which installation and which package: HandIn --installation \"<folder>\" \"<package>\"");
  }
  if (!m_port.OpenInstallation({reinterpret_cast<const std::uint8_t*>(asked->installation.data()), asked->installation.size()}))
  {
    return End(HAND_IN_NOT_ASKED, "the folder of the installation can't be opened.");
  }
  auto bytes = m_readFile(asked->package);
  if (!bytes)
  {
    return End(HAND_IN_NOT_ASKED, "the package can't be read.");
  }
  if (bytes->size() > PACKAGE_BYTES_MAX)
  {
    return End(HAND_IN_REFUSED, LineFor(DoorWord::TooLarge));
  }
  // What is wrong with it is said here without using up the door. Whoever reads it at the other end checks it anew.
  const auto package = ReadPackage(*bytes);
  if (!package)
  {
    return End(HAND_IN_REFUSED, LineFor(WordOf(package.error())));
  }
  Say("the package's number is " + CoreLibrary::DigitGroups(std::span(package->number).first(SHOWN_NUMBER_BYTES)) + ".");

  const auto door = m_port.EnterDoor();
  if (!door)
  {
    return End(HAND_IN_NO_DOOR,
               door.error() == Platform::PortFault::Closed
                 ? "no door is open. Press \"Bring in an app\" in a task first. If you did, another program was here before this one."
                 : "the door is not one of your own installation's, and nothing was sent.");
  }
  m_door = *door;
  m_sender.emplace(std::move(*bytes));
  static_cast<void>(m_sender->Send(m_port, *m_door)); // where it broke, ChannelClosed follows
  return {};
}

Platform::NextTurn HandInProgram::OnEvent(const Platform::Event& _event) noexcept
{
  if (std::holds_alternative<Platform::StopAsked>(_event))
  {
    return End(HAND_IN_CUT_SHORT, "stopped.");
  }
  if (std::holds_alternative<Platform::ChannelWritable>(_event))
  {
    if (m_sender && m_door)
    {
      static_cast<void>(m_sender->Send(m_port, *m_door));
    }
  }
  else if (const auto* message = std::get_if<Platform::MessageArrived>(&_event))
  {
    return OnWord(message->bytes);
  }
  else if (std::holds_alternative<Platform::ChannelClosed>(_event))
  {
    return End(HAND_IN_CUT_SHORT, "the installation closed the door without a word.");
  }
  return {};
}

Platform::NextTurn HandInProgram::OnWord(std::span<const std::uint8_t> _word) noexcept
{
  if (_word.size() != 1 || _word.front() == 0 || _word.front() > static_cast<std::uint8_t>(DOOR_WORD_LAST))
  {
    return End(HAND_IN_CUT_SHORT, "the installation said something that this program does not know.");
  }
  const auto word = static_cast<DoorWord>(_word.front());
  if (word != DoorWord::Whole)
  {
    return End(HAND_IN_REFUSED, LineFor(word));
  }
  return End(HAND_IN_DONE, "handed over. NeuronCore's screen says what comes of it, and nothing of it runs before you say yes there.");
}

Platform::NextTurn HandInProgram::End(std::uint32_t _exitStatus, std::string_view _line) noexcept
{
  Say(_line);
  return {.exitStatus = _exitStatus};
}

void HandInProgram::Say(std::string_view _line) noexcept
{
  // There is nobody else to tell where the console is gone.
  [[maybe_unused]] const auto written = m_port.WriteLine("HandIn: " + std::string(_line));
}

} // namespace Neuron::AppPackage
