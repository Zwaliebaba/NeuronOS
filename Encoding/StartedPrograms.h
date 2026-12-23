// Encoding/StartedPrograms.h
//
// The programs an installation runs without being called: the runtime reads them when it starts, and starts each once.
// The record is a value the object store keeps for the runtime, under STARTED_PROGRAMS_NAME. In the first stage the
// fixture tool writes it (Design/ActiveObjects.md, "What the first stage is made of").
//
// Whether a program's imports are those of its component is the runtime's to check. The record only says what each is.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/CallRecord.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Token.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t STARTED_PROGRAMS_VERSION = 1;
inline constexpr std::size_t STARTED_PROGRAMS_BYTES_MAX = std::size_t{1024} * 1024; // what a kept value may have
inline constexpr std::size_t STARTED_PROGRAMS_MAX = 16;
inline constexpr std::size_t PROGRAM_ARGUMENTS_BYTES_MAX = 4096;
inline constexpr std::size_t PROGRAM_IMPORTS_MAX = 64;

/// A name that is made up and no hash: 31 zero bytes and a 1.
inline constexpr Crypto::Hash256 STARTED_PROGRAMS_NAME{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                                       0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};

struct ConsoleImport
{
  bool operator==(const ConsoleImport&) const = default;
};

/// An active object, called by one of its interfaces.
struct ActiveObjectImport
{
  RemoteCapability capability;
  Crypto::Hash256 interfaceHash{};

  bool operator==(const ActiveObjectImport&) const = default;
};

/// An object whose state the program watches.
struct WatchImport
{
  Crypto::Hash256 object{};

  bool operator==(const WatchImport&) const = default;
};

/// The frame on the screen that the program's app has. A program that is handed one is a view: it is started when the person
/// opens its app, and not when the runtime starts (ADR-107).
struct ViewImport
{
  bool operator==(const ViewImport&) const = default;
};

using ProgramImport = std::variant<ConsoleImport, ActiveObjectImport, WatchImport, ViewImport>;

struct StartedProgram
{
  Crypto::Hash256 component{};
  Crypto::Hash256 app{}; // the app object whose publications hold the component
  Principal holder;      // whose capabilities it acts with
  std::vector<std::uint8_t> arguments;
  std::vector<ProgramImport> imports; // one for each import, in the order the component lists them

  bool operator==(const StartedProgram&) const = default;
};

struct StartedPrograms
{
  std::vector<StartedProgram> programs;

  bool operator==(const StartedPrograms&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStartedPrograms(const StartedPrograms& _programs) noexcept;
[[nodiscard]] std::expected<StartedPrograms, EncodingFault> ReadStartedPrograms(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
