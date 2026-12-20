// Fuzz/DescriptionFuzz/DescriptionFuzz.cpp
//
// The fuzz target of the description reader (AGENTS.md §3; ADR-022): libFuzzer hands PCode::ReadInterfaceDescription
// bytes it has made up, and this checks what the reader accepts. A description it accepts must hold what its users index by without checking again, and it must have the one spelling the reader
// promises: handed to ComponentWriter, which writes descriptions for the assembler and for ncc, it must come back as
// the bytes it was read from. That is the agreement between the one reader and the one writer that ADR-010 rests on.
//
// A description names other interfaces by their hashes, and no writer can make an interface from its hash. So each
// named interface is stood in for by one of no operations with a name of its own, which the writer names by its own
// hash: the bytes that come back are the bytes that went in, with the stand-ins' hashes where the named ones were.
// Anything else stops the process, and libFuzzer keeps the input that did it.
#include "pch.h"
#include "Tools/ComponentWriter/InterfaceParts.h"
#include "PCode/InterfaceDescription.h"
#include "PCode/InterfaceEncoding.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::DescriptionFuzz
{
namespace
{

/// Stops the process when a promise does not hold: libFuzzer reports it and keeps the input.
void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

[[nodiscard]] std::string_view TextOf(std::span<const std::uint8_t> _bytes) noexcept
{
  return {reinterpret_cast<const char*>(_bytes.data()), _bytes.size()};
}

/// Each table a description's parts index into holds what they say it holds, so the accessors stay inside it.
void CheckIndexes(const PCode::InterfaceDescription& _description) noexcept
{
  Require(_description.namedInterfaceHashes.size() == std::size_t{_description.namedInterfaceCount} * PCode::INTERFACE_HASH_BYTES);
  for (const PCode::OperationDescription& operation : _description.operations)
  {
    Require(std::uint64_t{operation.firstProtocolStep} + _description.stateCount <= _description.protocolSteps.size());
    Require(std::uint64_t{operation.firstValue} + operation.parameterCount + operation.resultCount <= _description.values.size());
  }
  for (const PCode::ValueDescription& value : _description.values)
  {
    Require(std::uint64_t{value.firstRun} + value.runCount <= _description.runs.size());
  }
  for (const PCode::ValueRun& run : _description.runs)
  {
    Require(run.handleInterface <= _description.namedInterfaceCount);
  }
}

[[nodiscard]] std::vector<ComponentWriter::ValueParts> PartsOf(const PCode::InterfaceDescription& _description,
                                                               std::span<const PCode::ValueDescription> _values)
{
  std::vector<ComponentWriter::ValueParts> parts;
  for (const PCode::ValueDescription& value : _values)
  {
    ComponentWriter::ValueParts valueParts{.shape = static_cast<std::uint8_t>(value.shape), .elementBytes = value.elementBytes, .runs = {}};
    for (const PCode::ValueRun& run : _description.RunsOf(value))
    {
      // A named interface's place counts from 1, and it is the stand-in at that place in the set handed to the writer.
      const std::uint32_t target = run.handleInterface == 0 ? ComponentWriter::HANDLE_OF_ITSELF : std::uint32_t{run.handleInterface};
      valueParts.runs.push_back({.kind = static_cast<std::uint8_t>(run.kind),
                                 .handleMode = static_cast<std::uint8_t>(run.handleMode),
                                 .handleTarget = target,
                                 .count = run.count,
                                 .placeBytes = run.placeBytes});
    }
    parts.push_back(std::move(valueParts));
  }
  return parts;
}

/// The description as the parts a front hands the writer.
[[nodiscard]] ComponentWriter::InterfaceParts PartsOf(const PCode::InterfaceDescription& _description)
{
  ComponentWriter::InterfaceParts parts{.name = TextOf(_description.name),
                                        .linkKind = static_cast<std::uint8_t>(_description.linkKind),
                                        .stateCount = _description.stateCount,
                                        .operations = {}};
  for (const PCode::OperationDescription& operation : _description.operations)
  {
    ComponentWriter::OperationParts operationParts{.name = TextOf(operation.name),
                                                   .kind = static_cast<std::uint8_t>(operation.kind),
                                                   .protocol = {},
                                                   .parameters = PartsOf(_description, _description.ParametersOf(operation)),
                                                   .results = PartsOf(_description, _description.ResultsOf(operation))};
    for (const PCode::ProtocolStep& step : _description.ProtocolOf(operation))
    {
      operationParts.protocol.push_back(
        {.isAllowed = step.allowed, .stateWhenDone = step.stateWhenDone, .stateWhenNone = step.stateWhenNone});
    }
    parts.operations.push_back(std::move(operationParts));
  }
  return parts;
}

} // namespace
} // namespace Neuron::DescriptionFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  namespace Fuzz = Neuron::DescriptionFuzz;
  namespace PCode = Neuron::PCode;
  namespace Writer = Neuron::ComponentWriter;

  const std::span<const std::uint8_t> bytes(_data, _size);
  PCode::InterfaceDescription description{};
  const PCode::DescriptionFault fault = PCode::ReadInterfaceDescription(bytes, description);
  if (fault != PCode::DescriptionFault::None)
  {
    return 0;
  }
  Fuzz::CheckIndexes(description);

  // The interface first, then a stand-in for each interface it names, in the order of their places. A stand-in has
  // no operation and the interface has at least one, since every interface it names is named by a value, so none of
  // them is the interface; their names tell them apart from each other.
  std::vector<std::string> standInNames;
  for (std::uint32_t place = 1; place <= description.namedInterfaceCount; ++place)
  {
    standInNames.push_back(std::format("Named{}", place));
  }
  std::vector<Writer::InterfaceParts> interfaces;
  interfaces.push_back(Fuzz::PartsOf(description));
  for (const std::string& name : standInNames)
  {
    interfaces.push_back({.name = name, .linkKind = static_cast<std::uint8_t>(PCode::LinkKind::Fused), .stateCount = 1, .operations = {}});
  }

  // The ceiling leaves room for the stand-ins, which are far smaller than this each.
  constexpr std::size_t STAND_IN_BYTES_MAX = 64;
  const auto encoded = Writer::EncodeInterfaces(interfaces, _size + standInNames.size() * STAND_IN_BYTES_MAX);
  Fuzz::Require(encoded.has_value());

  // What went in, with the stand-ins' hashes where the named interfaces' were.
  std::vector<std::uint8_t> expected(bytes.begin(), bytes.end());
  if (!standInNames.empty())
  {
    const auto hashesAt = static_cast<std::size_t>(description.namedInterfaceHashes.data() - _data);
    for (std::size_t place = 0; place < standInNames.size(); ++place)
    {
      const auto& hash = (*encoded)[place + 1].hash;
      std::ranges::copy(hash, expected.begin() + static_cast<std::ptrdiff_t>(hashesAt + place * PCode::INTERFACE_HASH_BYTES));
    }
  }
  Fuzz::Require((*encoded)[0].description == expected);
  return 0;
}
