// AppPackage/HandInProgram.h
//
// What HandIn runs (ADR-142): a small program that a person starts to bring one app's package into the installation they
// have open. It sends the bytes through the door, says the package's number and what was found, and ends. It is not part
// of the installation and holds nothing of it, and the installation believes nothing it says.
//
//   HandIn --installation "C:\NeuronCore\home" "C:\Apps\Board.package"
#pragma once

#include "AppPackage/PackageTransfer.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::AppPackage
{

/// How HandIn ends.
inline constexpr std::uint32_t HAND_IN_DONE = 0;
inline constexpr std::uint32_t HAND_IN_REFUSED = 1;   // the package is not one, or the installation did not take it
inline constexpr std::uint32_t HAND_IN_NOT_ASKED = 2; // the command line
inline constexpr std::uint32_t HAND_IN_NO_DOOR = 3;   // nobody opened the door, or somebody else went through it
inline constexpr std::uint32_t HAND_IN_CUT_SHORT = 4; // the installation went away before it said a word

/// Reads the file at a path, given as UTF-8, as far as PACKAGE_BYTES_MAX and one byte more. Nothing where it can't be read.
using FileReader = std::function<std::optional<std::vector<std::uint8_t>>(std::string_view)>;

class HandInProgram final : public Platform::Program
{
public:
  /// The port outlives the program. Its start-up bytes are the command line.
  HandInProgram(Platform::Port& _port, FileReader _readFile) noexcept;

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

private:
  [[nodiscard]] Platform::NextTurn End(std::uint32_t _exitStatus, std::string_view _line) noexcept;
  [[nodiscard]] Platform::NextTurn OnWord(std::span<const std::uint8_t> _word) noexcept;
  void Say(std::string_view _line) noexcept;

  Platform::Port& m_port;
  FileReader m_readFile;
  std::optional<Platform::ChannelId> m_door;
  std::optional<PackageSender> m_sender;
};

} // namespace Neuron::AppPackage
