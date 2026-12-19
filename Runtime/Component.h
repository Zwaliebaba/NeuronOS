// Runtime/Component.h
//
// A component that has been verified (Design/Components.md, "The component file"; AGENTS.md R27). The only way to
// get one is Component::Verify, so a function that takes a Component takes bytes every rule has been checked on, and
// the interpreter checks none of them again.
//
// A Component owns a copy of its file. Nothing else can change the bytes after they were checked, and the code is
// run from that copy as it is: there is no decoded form of an instruction.
#pragma once

#include "Crypto/Hash256.h"
#include "PCode/ComponentFile.h"
#include "PCode/InterfaceDescription.h"
#include "PCode/InterfaceEncoding.h"
#include "Runtime/VerifyFault.h"

#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Runtime
{

/// One entry of a component's list of interfaces, read and checked.
struct ComponentInterface
{
  PCode::InterfaceRole role = PCode::InterfaceRole::Imported;
  Crypto::Hash256 hash{};                         // of its kind and its description: the interface's name
  PCode::InterfaceDescription description;        // views of the component's own copy of its file
  std::vector<std::uint32_t> namedInterfaces;     // for each interface this one names, in its order: its place in the list
  std::vector<std::uint32_t> operationSlotCounts; // for each operation: the slots a call passes, less the time to wait
  std::uint32_t firstExport = 0;                  // exported: the place of its first operation in the exports section
  std::uint32_t handleNumber = 0;                 // imported: the handle the instance is handed for it, from 1
};

/// The slots a call of this operation passes after the one that receives the outcome: the handle, then the
/// parameters and the results as "What `calli` reads" lays them out. The time to wait, on a splittable interface, is
/// not counted.
[[nodiscard]] std::uint32_t OperationSlotCount(const PCode::InterfaceDescription& _description,
                                               const PCode::OperationDescription& _operation) noexcept;

class Component
{
public:
  /// Checks every rule on the bytes of a component file. The caller bounds the size of what it passes: the copy
  /// kept is that size, and the tables made here grow with it and with nothing else. They can be several times the
  /// file: an operation of 8 bytes in a description becomes some 40 bytes of tables (measured: 255 MiB of tables
  /// for a file of 63.5 MiB made of nothing else).
  [[nodiscard]] static std::expected<Component, VerifyError> Verify(std::span<const std::uint8_t> _file) noexcept;

  Component(Component&&) noexcept = default;
  Component& operator=(Component&&) noexcept = default;
  Component(const Component&) = delete;
  Component& operator=(const Component&) = delete;
  ~Component() = default;

  [[nodiscard]] const PCode::ComponentHeader& Header() const noexcept;
  [[nodiscard]] std::span<const std::uint8_t> File() const noexcept;
  [[nodiscard]] std::span<const ComponentInterface> Interfaces() const noexcept;

  /// The functions' records. Function number n, from 1, is at n - 1.
  [[nodiscard]] std::span<const PCode::FunctionRecord> Functions() const noexcept;

  /// The code section's bytes: 8 for each instruction, little-endian.
  [[nodiscard]] std::span<const std::uint8_t> Code() const noexcept;

  /// The constants section's bytes: 8 for each constant, little-endian.
  [[nodiscard]] std::span<const std::uint8_t> Constants() const noexcept;

  [[nodiscard]] std::span<const std::uint8_t> MemoryImage() const noexcept;

  /// The number of the function that carries out an exported operation, by its place in the exports section. Zero,
  /// which is no function's number, for a place the section does not have.
  [[nodiscard]] std::uint32_t ExportedFunction(std::uint32_t _exportIndex) const noexcept;

private:
  Component() noexcept = default;

  [[nodiscard]] VerifyError VerifyFile() noexcept;
  [[nodiscard]] VerifyError VerifyMemory() const noexcept;
  [[nodiscard]] VerifyError VerifyInterfaces() noexcept;
  [[nodiscard]] VerifyError VerifyFunctions() noexcept;
  [[nodiscard]] VerifyError VerifyExports() const noexcept;
  [[nodiscard]] VerifyError VerifyCode() const noexcept;
  [[nodiscard]] VerifyError VerifyConstants() const noexcept;
  [[nodiscard]] VerifyFault VerifyInstruction(std::uint64_t _word, const PCode::FunctionRecord& _function) const noexcept;

  [[nodiscard]] std::span<const std::uint8_t> Section(std::uint64_t _offset, std::uint64_t _byteCount) const noexcept;

  std::vector<std::uint8_t> m_file;
  PCode::ComponentHeader m_header{};
  PCode::ComponentLayout m_layout{};
  std::vector<ComponentInterface> m_interfaces;
  std::vector<PCode::FunctionRecord> m_functions;
};

} // namespace Neuron::Runtime
