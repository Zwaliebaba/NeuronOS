// Tools/ComponentWriter/InterfaceParts.cpp
#include "pch.h"
#include "Tools/ComponentWriter/InterfaceParts.h"
#include "CoreLibrary/ByteWriter.h"
#include "Crypto/ConstantTime.h"
#include "Crypto/HashKind.h"
#include "PCode/InterfaceEncoding.h"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace Neuron::ComponentWriter
{

namespace
{

// The fields a count goes in: a name's length, the states, the interfaces named and an operation's values are one
// byte each; the operations and a value's runs are two.
constexpr std::size_t ONE_BYTE_COUNT_MAX = std::numeric_limits<std::uint8_t>::max();
constexpr std::size_t TWO_BYTE_COUNT_MAX = std::numeric_limits<std::uint16_t>::max();

[[nodiscard]] bool IsHandleOfAnother(const RunParts& _run) noexcept
{
  return static_cast<PCode::ValueKind>(_run.kind) == PCode::ValueKind::Handle && _run.handleTarget != HANDLE_OF_ITSELF;
}

// The other interfaces an interface names, in the order its values first name them.
[[nodiscard]] WriteFault TargetsOf(const InterfaceParts& _entry, std::size_t _interfaceCount,
                                   std::vector<std::uint32_t>& _outTargets) noexcept
{
  _outTargets.clear();
  for (const OperationParts& operation : _entry.operations)
  {
    for (const std::vector<ValueParts>* values : {&operation.parameters, &operation.results})
    {
      for (const ValueParts& value : *values)
      {
        for (const RunParts& run : value.runs)
        {
          if (!IsHandleOfAnother(run))
          {
            continue;
          }
          if (run.handleTarget >= _interfaceCount)
          {
            return WriteFault::NoSuchInterface;
          }
          if (std::ranges::find(_outTargets, run.handleTarget) == _outTargets.end())
          {
            if (_outTargets.size() >= ONE_BYTE_COUNT_MAX)
            {
              return WriteFault::CountOutOfRange;
            }
            _outTargets.push_back(run.handleTarget);
          }
        }
      }
    }
  }
  return WriteFault::None;
}

// True when every count of the interface fits the field it is written in.
[[nodiscard]] bool CountsFit(const InterfaceParts& _entry) noexcept
{
  if (_entry.name.size() > ONE_BYTE_COUNT_MAX || _entry.stateCount > ONE_BYTE_COUNT_MAX || _entry.operations.size() > TWO_BYTE_COUNT_MAX)
  {
    return false;
  }
  for (const OperationParts& operation : _entry.operations)
  {
    if (operation.name.size() > ONE_BYTE_COUNT_MAX || operation.parameters.size() > ONE_BYTE_COUNT_MAX ||
        operation.results.size() > ONE_BYTE_COUNT_MAX || operation.protocol.size() != _entry.stateCount)
    {
      return false;
    }
    for (const std::vector<ValueParts>* values : {&operation.parameters, &operation.results})
    {
      for (const ValueParts& value : *values)
      {
        if (value.runs.size() > TWO_BYTE_COUNT_MAX)
        {
          return false;
        }
      }
    }
  }
  return true;
}

void WriteName(CoreLibrary::ByteWriter& _writer, std::string_view _name) noexcept
{
  _writer.WriteU8(static_cast<std::uint8_t>(_name.size()));
  for (const char character : _name)
  {
    _writer.WriteU8(static_cast<std::uint8_t>(character));
  }
}

// One interface's description. Every interface in `_targets` has been encoded, so its hash is in `_encoded`.
[[nodiscard]] WriteFault EncodeDescription(const InterfaceParts& _entry, std::span<const std::uint32_t> _targets,
                                           std::span<const EncodedInterface> _encoded, std::size_t _descriptionBytesMax,
                                           EncodedInterface& _outEncoded) noexcept
{
  if (!CountsFit(_entry))
  {
    return WriteFault::CountOutOfRange;
  }
  // An interface is its hash. Two of the set that are one interface, handed in twice, are named once: `named` is
  // the places whose hashes differ, in the order they were first named, and `numbers` is each target's number
  // among them, from 1.
  std::vector<std::uint32_t> named;
  std::vector<std::uint16_t> numbers;
  named.reserve(_targets.size());
  numbers.reserve(_targets.size());
  for (const std::uint32_t target : _targets)
  {
    const auto same = std::ranges::find_if(named, [&](std::uint32_t _other)
                                           { return Crypto::ConstantTimeEqual(_encoded[_other].hash, _encoded[target].hash); });
    numbers.push_back(static_cast<std::uint16_t>(same - named.begin() + 1));
    if (same == named.end())
    {
      named.push_back(target);
    }
  }

  // A write that does not fit is remembered by the writer, and asked about once at the end.
  CoreLibrary::ByteWriter writer(_descriptionBytesMax);
  writer.WriteU32(PCode::INTERFACE_ENCODING_VERSION);
  writer.WriteU8(_entry.linkKind);
  writer.WriteU8(static_cast<std::uint8_t>(_entry.stateCount));
  writer.WriteU16(static_cast<std::uint16_t>(_entry.operations.size()));
  writer.WriteU8(static_cast<std::uint8_t>(named.size()));
  WriteName(writer, _entry.name);
  for (const std::uint32_t target : named)
  {
    writer.WriteBytes(_encoded[target].hash);
  }
  for (const OperationParts& operation : _entry.operations)
  {
    WriteName(writer, operation.name);
    writer.WriteU8(operation.kind);
    writer.WriteU8(static_cast<std::uint8_t>(operation.parameters.size()));
    writer.WriteU8(static_cast<std::uint8_t>(operation.results.size()));
    for (const ProtocolStepParts& step : operation.protocol)
    {
      // A state the operation is not allowed in has nothing after it.
      const std::array<std::uint8_t, 3> bytes =
        step.isAllowed ? std::array<std::uint8_t, 3>{1, step.stateWhenDone, step.stateWhenNone} : std::array<std::uint8_t, 3>{0, 0, 0};
      writer.WriteBytes(bytes);
    }
    for (const std::vector<ValueParts>* values : {&operation.parameters, &operation.results})
    {
      for (const ValueParts& value : *values)
      {
        writer.WriteU8(value.shape);
        writer.WriteU32(value.elementBytes);
        writer.WriteU16(static_cast<std::uint16_t>(value.runs.size()));
        for (const RunParts& run : value.runs)
        {
          std::uint16_t handleInterface = 0;
          if (IsHandleOfAnother(run))
          {
            const auto found = std::ranges::find(_targets, run.handleTarget);
            handleInterface = numbers[static_cast<std::size_t>(found - _targets.begin())];
          }
          writer.WriteU8(run.kind);
          writer.WriteU8(run.handleMode);
          writer.WriteU16(handleInterface);
          writer.WriteU32(run.count);
          writer.WriteU32(run.placeBytes);
        }
      }
    }
  }
  if (writer.Failed())
  {
    return WriteFault::TooLarge;
  }
  _outEncoded.description = writer.TakeBytes();
  _outEncoded.hash = Crypto::HashOf(Crypto::HashKind::Interface, _outEncoded.description);
  return WriteFault::None;
}

} // namespace

// One that names another holds the other's hash, so the other is written first; this walks them in that order
// without calling itself, so that a long chain is not a deep stack.
std::expected<std::vector<EncodedInterface>, WriteError> EncodeInterfaces(std::span<const InterfaceParts> _interfaces,
                                                                          std::size_t _bytesMax) noexcept
{
  std::size_t remainingBytes = _bytesMax; // of the ceiling, which is for all the descriptions together
  enum class Progress : std::uint8_t
  {
    NotStarted,
    Waiting, // for an interface it names
    Done
  };
  const std::size_t count = _interfaces.size();
  if (count > std::numeric_limits<std::uint32_t>::max())
  {
    return std::unexpected(WriteError{.fault = WriteFault::CountOutOfRange, .interfaceIndex = 0});
  }
  std::vector<EncodedInterface> encoded(count);
  std::vector<Progress> progress(count, Progress::NotStarted);
  std::vector<std::vector<std::uint32_t>> targets(count);
  std::vector<std::uint32_t> waiting;
  for (std::uint32_t root = 0; root < count; ++root)
  {
    if (progress[root] != Progress::NotStarted)
    {
      continue;
    }
    waiting.push_back(root);
    while (!waiting.empty())
    {
      const std::uint32_t current = waiting.back();
      if (progress[current] == Progress::NotStarted)
      {
        const WriteFault fault = TargetsOf(_interfaces[current], count, targets[current]);
        if (fault != WriteFault::None)
        {
          return std::unexpected(WriteError{.fault = fault, .interfaceIndex = current});
        }
        progress[current] = Progress::Waiting;
      }
      const auto pending =
        std::ranges::find_if(targets[current], [&progress](std::uint32_t _target) { return progress[_target] != Progress::Done; });
      if (pending != targets[current].end())
      {
        // An interface that is waiting, named again, would have to hold its own hash.
        if (progress[*pending] == Progress::Waiting)
        {
          return std::unexpected(WriteError{.fault = WriteFault::InterfaceNamesItself, .interfaceIndex = current});
        }
        waiting.push_back(*pending);
        continue;
      }
      const WriteFault fault = EncodeDescription(_interfaces[current], targets[current], encoded, remainingBytes, encoded[current]);
      if (fault != WriteFault::None)
      {
        return std::unexpected(WriteError{.fault = fault, .interfaceIndex = current});
      }
      remainingBytes -= encoded[current].description.size();
      progress[current] = Progress::Done;
      waiting.pop_back();
    }
  }
  return encoded;
}

} // namespace Neuron::ComponentWriter
