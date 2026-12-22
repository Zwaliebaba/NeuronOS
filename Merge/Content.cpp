// Merge/Content.cpp
#include "pch.h"
#include "Merge/Content.h"

#include "CoreLibrary/ByteReader.h"
#include "CoreLibrary/ByteWriter.h"

#include <algorithm>
#include <optional>
#include <set>
#include <utility>
#include <variant>

namespace Neuron::Merge
{

namespace
{
// The numbers below are the format. None is ever changed or used again (ADR-053).

constexpr std::uint8_t OBJECT_ITSELF = 1;
constexpr std::uint8_t OBJECT_NESTED = 2;

constexpr std::uint8_t NAME_OF_THIS_CHANGE = 1;
constexpr std::uint8_t NAME_OF_ANOTHER_CHANGE = 2;

constexpr std::uint8_t OPERATION_COUNTER_ADD = 1;
constexpr std::uint8_t OPERATION_REGISTER_WRITE = 2;
constexpr std::uint8_t OPERATION_SET_ADD = 3;
constexpr std::uint8_t OPERATION_SET_REMOVE = 4;
constexpr std::uint8_t OPERATION_MAP_PUT = 5;
constexpr std::uint8_t OPERATION_SEQUENCE_INSERT = 6;
constexpr std::uint8_t OPERATION_SEQUENCE_REMOVE = 7;

constexpr std::uint8_t PUT_NOTHING = 1;
constexpr std::uint8_t PUT_VALUE = 2;
constexpr std::uint8_t PUT_OBJECT = 3;

constexpr std::uint8_t INSERT_AT_START = 1;
constexpr std::uint8_t INSERT_AFTER = 2;

/// The fewest bytes an operation takes, and a name: what a count is held against before anything is reserved for it.
constexpr std::size_t OPERATION_BYTES_MIN = 6;
constexpr std::size_t NAME_BYTES_MIN = 5;

constexpr ChangeId NO_CHANGE{};

[[nodiscard]] bool IsObjectKind(std::uint8_t _number) noexcept
{
  return _number >= static_cast<std::uint8_t>(ObjectKind::Counter) && _number <= static_cast<std::uint8_t>(ObjectKind::Sequence);
}

[[nodiscard]] OperationId IdOf(const MapOperationBody& _body) noexcept
{
  if (const MapPut* put = std::get_if<MapPut>(&_body))
  {
    return put->id;
  }
  if (const CounterAdd* add = std::get_if<CounterAdd>(&_body))
  {
    return add->id;
  }
  if (const RegisterWrite* write = std::get_if<RegisterWrite>(&_body))
  {
    return write->id;
  }
  if (const SetAdd* add = std::get_if<SetAdd>(&_body))
  {
    return add->id;
  }
  if (const SetRemove* remove = std::get_if<SetRemove>(&_body))
  {
    return remove->id;
  }
  if (const SequenceInsert* insert = std::get_if<SequenceInsert>(&_body))
  {
    return insert->id;
  }
  if (const SequenceRemove* remove = std::get_if<SequenceRemove>(&_body))
  {
    return remove->id;
  }
  return OperationId{};
}

/// Calls `_visit` with every id the operation names: its object, unless that is the object itself, and what its body
/// names. `Operation` is `MapOperation` or `const MapOperation`, and `_visit` gets an id it may change in the first
/// case. It is called with a pointer to the id and returns nothing.
template <typename Operation, typename Fn> void ForEachName(Operation& _operation, const Fn& _visit) noexcept
{
  if (_operation.object != MAP_ROOT)
  {
    _visit(_operation.object);
  }
  if (auto* put = std::get_if<MapPut>(&_operation.body))
  {
    std::ranges::for_each(put->replaces, _visit);
  }
  else if (auto* write = std::get_if<RegisterWrite>(&_operation.body))
  {
    std::ranges::for_each(write->replaces, _visit);
  }
  else if (auto* setRemove = std::get_if<SetRemove>(&_operation.body))
  {
    std::ranges::for_each(setRemove->removes, _visit);
  }
  else if (auto* insert = std::get_if<SequenceInsert>(&_operation.body))
  {
    if (insert->after != SEQUENCE_START)
    {
      _visit(insert->after);
    }
  }
  else if (auto* sequenceRemove = std::get_if<SequenceRemove>(&_operation.body))
  {
    std::ranges::for_each(sequenceRemove->removes, _visit);
  }
}

/// Writes one change's content. Every step after a fault does nothing, so a caller asks once at the end.
class ContentWriter
{
public:
  ContentWriter(const ChangeId& _ownChange, std::uint64_t _ownHeight) noexcept
    : m_writer(CONTENT_BYTES_MAX),
      m_ownChange(_ownChange),
      m_ownHeight(_ownHeight)
  {
  }

  void Require(bool _holds, ContentFault _fault) noexcept
  {
    if (!_holds && m_fault == ContentFault::None)
    {
      m_fault = _fault;
    }
  }

  void Operation(const MapOperation& _operation, std::uint32_t _number) noexcept
  {
    const OperationId id = IdOf(_operation.body);
    Require(id.change == m_ownChange && id.height == m_ownHeight && id.index == _number, ContentFault::NotOneChange);
    m_number = _number;

    if (_operation.object == MAP_ROOT)
    {
      m_writer.WriteU8(OBJECT_ITSELF);
    }
    else
    {
      m_writer.WriteU8(OBJECT_NESTED);
      Name(_operation.object);
    }

    if (const CounterAdd* add = std::get_if<CounterAdd>(&_operation.body))
    {
      m_writer.WriteU8(OPERATION_COUNTER_ADD);
      // Two's complement, as the conversion to unsigned gives it on every machine.
      m_writer.WriteU64(static_cast<std::uint64_t>(add->amount));
    }
    else if (const RegisterWrite* write = std::get_if<RegisterWrite>(&_operation.body))
    {
      m_writer.WriteU8(OPERATION_REGISTER_WRITE);
      Bytes(write->value);
      Names(write->replaces);
    }
    else if (const SetAdd* setAdd = std::get_if<SetAdd>(&_operation.body))
    {
      m_writer.WriteU8(OPERATION_SET_ADD);
      Bytes(setAdd->element);
    }
    else if (const SetRemove* setRemove = std::get_if<SetRemove>(&_operation.body))
    {
      m_writer.WriteU8(OPERATION_SET_REMOVE);
      Names(setRemove->removes);
    }
    else if (const MapPut* put = std::get_if<MapPut>(&_operation.body))
    {
      m_writer.WriteU8(OPERATION_MAP_PUT);
      Bytes(put->key);
      if (const Value* value = std::get_if<Value>(&put->content))
      {
        m_writer.WriteU8(PUT_VALUE);
        Bytes(*value);
      }
      else if (const ObjectKind* kind = std::get_if<ObjectKind>(&put->content))
      {
        const std::uint32_t number = static_cast<std::uint32_t>(*kind);
        Require(number <= 0xFFu && IsObjectKind(static_cast<std::uint8_t>(number)), ContentFault::Malformed);
        m_writer.WriteU8(PUT_OBJECT);
        m_writer.WriteU8(static_cast<std::uint8_t>(number));
      }
      else
      {
        Require(std::holds_alternative<std::monostate>(put->content), ContentFault::Malformed);
        m_writer.WriteU8(PUT_NOTHING);
      }
      Names(put->replaces);
    }
    else if (const SequenceInsert* insert = std::get_if<SequenceInsert>(&_operation.body))
    {
      m_writer.WriteU8(OPERATION_SEQUENCE_INSERT);
      if (insert->after == SEQUENCE_START)
      {
        m_writer.WriteU8(INSERT_AT_START);
      }
      else
      {
        m_writer.WriteU8(INSERT_AFTER);
        Name(insert->after);
      }
      Bytes(insert->element);
    }
    else if (const SequenceRemove* sequenceRemove = std::get_if<SequenceRemove>(&_operation.body))
    {
      m_writer.WriteU8(OPERATION_SEQUENCE_REMOVE);
      Names(sequenceRemove->removes);
    }
    else
    {
      Require(false, ContentFault::Malformed);
    }
  }

  void U16(std::uint16_t _value) noexcept
  {
    m_writer.WriteU16(_value);
  }

  void U32(std::uint32_t _value) noexcept
  {
    m_writer.WriteU32(_value);
  }

  [[nodiscard]] ContentFault Finish(std::vector<std::uint8_t>& _outBytes) noexcept
  {
    Require(!m_writer.Failed(), ContentFault::TooLarge);
    if (m_fault == ContentFault::None)
    {
      _outBytes = m_writer.TakeBytes();
    }
    return m_fault;
  }

private:
  void Name(const OperationId& _name) noexcept
  {
    if (_name.change == m_ownChange)
    {
      // An earlier operation of this change, and so of its height.
      Require(_name.height == m_ownHeight && _name.index < m_number, ContentFault::Malformed);
      m_writer.WriteU8(NAME_OF_THIS_CHANGE);
      m_writer.WriteU32(_name.index);
    }
    else
    {
      Require(_name.change != NO_CHANGE, ContentFault::Malformed);
      m_writer.WriteU8(NAME_OF_ANOTHER_CHANGE);
      m_writer.WriteBytes(_name.change);
      m_writer.WriteU32(_name.index);
    }
  }

  void Names(const std::vector<OperationId>& _names) noexcept
  {
    Require(_names.size() <= NAMED_OPERATIONS_MAX, ContentFault::Malformed);
    if (m_fault != ContentFault::None)
    {
      return;
    }
    m_writer.WriteU32(static_cast<std::uint32_t>(_names.size()));
    for (const OperationId& name : _names)
    {
      Name(name);
    }
  }

  void Bytes(const Value& _value) noexcept
  {
    Require(_value.size() <= VALUE_BYTES_MAX, ContentFault::Malformed);
    if (m_fault != ContentFault::None)
    {
      return;
    }
    m_writer.WriteU32(static_cast<std::uint32_t>(_value.size()));
    m_writer.WriteBytes(_value);
  }

  CoreLibrary::ByteWriter m_writer;
  ChangeId m_ownChange;
  std::uint64_t m_ownHeight;
  std::uint32_t m_number = 0;
  ContentFault m_fault = ContentFault::None;
};

/// Reads one change's content. A read that fails says so, and the caller stops.
class ContentReader
{
public:
  ContentReader(std::span<const std::uint8_t> _bytes, const ChangeId& _ownChange, std::uint64_t _ownHeight) noexcept
    : m_reader(_bytes),
      m_ownChange(_ownChange),
      m_ownHeight(_ownHeight)
  {
  }

  [[nodiscard]] bool U16(std::uint16_t& _outValue) noexcept
  {
    return m_reader.ReadU16(_outValue);
  }

  /// A count of four bytes, which is at most `_maxCount` and at most what the bytes left could hold at
  /// `_elementBytesMin` each: nothing is reserved for a count that the bytes can't back (AGENTS.md R16).
  [[nodiscard]] bool Count(std::size_t _maxCount, std::size_t _elementBytesMin, std::uint32_t& _outCount) noexcept
  {
    std::uint32_t count = 0;
    if (!m_reader.ReadU32(count) || count > _maxCount || count > m_reader.RemainingBytes() / _elementBytesMin)
    {
      return false;
    }
    _outCount = count;
    return true;
  }

  [[nodiscard]] bool IsAtEnd() const noexcept
  {
    return m_reader.RemainingBytes() == 0;
  }

  [[nodiscard]] bool Operation(std::uint32_t _number, MapOperation& _outOperation) noexcept
  {
    m_number = _number;
    const OperationId id{m_ownHeight, m_ownChange, _number};

    std::uint8_t objectForm = 0;
    if (!m_reader.ReadU8(objectForm))
    {
      return false;
    }
    OperationId object = MAP_ROOT;
    if (objectForm == OBJECT_NESTED)
    {
      if (!Name(object))
      {
        return false;
      }
    }
    else if (objectForm != OBJECT_ITSELF)
    {
      return false;
    }

    std::uint8_t kind = 0;
    if (!m_reader.ReadU8(kind))
    {
      return false;
    }
    std::optional<MapOperationBody> body;
    switch (kind)
    {
    case OPERATION_COUNTER_ADD:
    {
      std::uint64_t amount = 0;
      if (!m_reader.ReadU64(amount))
      {
        return false;
      }
      // Since C++20 this conversion is defined: the two's complement reading of the eight bytes.
      body = CounterAdd{id, static_cast<std::int64_t>(amount)};
      break;
    }
    case OPERATION_REGISTER_WRITE:
    {
      RegisterWrite write{id, {}, {}};
      if (!Bytes(write.value) || !Names(write.replaces))
      {
        return false;
      }
      body = std::move(write);
      break;
    }
    case OPERATION_SET_ADD:
    {
      SetAdd add{id, {}};
      if (!Bytes(add.element))
      {
        return false;
      }
      body = std::move(add);
      break;
    }
    case OPERATION_SET_REMOVE:
    {
      SetRemove remove{id, {}};
      if (!Names(remove.removes))
      {
        return false;
      }
      body = std::move(remove);
      break;
    }
    case OPERATION_MAP_PUT:
    {
      MapPut put{id, {}, {}, {}};
      std::uint8_t contentForm = 0;
      if (!Bytes(put.key) || !m_reader.ReadU8(contentForm))
      {
        return false;
      }
      if (contentForm == PUT_VALUE)
      {
        Value value;
        if (!Bytes(value))
        {
          return false;
        }
        put.content = std::move(value);
      }
      else if (contentForm == PUT_OBJECT)
      {
        std::uint8_t objectKind = 0;
        if (!m_reader.ReadU8(objectKind) || !IsObjectKind(objectKind))
        {
          return false;
        }
        put.content = static_cast<ObjectKind>(objectKind);
      }
      else if (contentForm != PUT_NOTHING)
      {
        return false;
      }
      if (!Names(put.replaces))
      {
        return false;
      }
      body = std::move(put);
      break;
    }
    case OPERATION_SEQUENCE_INSERT:
    {
      SequenceInsert insert{id, SEQUENCE_START, {}};
      std::uint8_t place = 0;
      if (!m_reader.ReadU8(place))
      {
        return false;
      }
      if (place == INSERT_AFTER)
      {
        if (!Name(insert.after))
        {
          return false;
        }
      }
      else if (place != INSERT_AT_START)
      {
        return false;
      }
      if (!Bytes(insert.element))
      {
        return false;
      }
      body = std::move(insert);
      break;
    }
    case OPERATION_SEQUENCE_REMOVE:
    {
      SequenceRemove remove{id, {}};
      if (!Names(remove.removes))
      {
        return false;
      }
      body = std::move(remove);
      break;
    }
    default:
      return false;
    }
    if (!body.has_value())
    {
      return false;
    }
    _outOperation.object = object;
    _outOperation.body = std::move(*body);
    return true;
  }

private:
  [[nodiscard]] bool Name(OperationId& _outName) noexcept
  {
    std::uint8_t form = 0;
    std::uint32_t index = 0;
    if (!m_reader.ReadU8(form))
    {
      return false;
    }
    if (form == NAME_OF_THIS_CHANGE)
    {
      if (!m_reader.ReadU32(index) || index >= m_number)
      {
        return false;
      }
      _outName = OperationId{m_ownHeight, m_ownChange, index};
      return true;
    }
    if (form != NAME_OF_ANOTHER_CHANGE)
    {
      return false;
    }
    std::span<const std::uint8_t> hash;
    if (!m_reader.ReadBytes(Crypto::HASH256_BYTES, hash) || !m_reader.ReadU32(index))
    {
      return false;
    }
    OperationId name{0, {}, index};
    std::ranges::copy(hash, name.change.begin());
    // A change that is named in full is another change, and no change is named by zeros.
    if (name.change == NO_CHANGE || name.change == m_ownChange)
    {
      return false;
    }
    _outName = name;
    return true;
  }

  [[nodiscard]] bool Names(std::vector<OperationId>& _outNames) noexcept
  {
    std::uint32_t count = 0;
    if (!Count(NAMED_OPERATIONS_MAX, NAME_BYTES_MIN, count))
    {
      return false;
    }
    std::vector<OperationId> names(count);
    for (OperationId& name : names)
    {
      if (!Name(name))
      {
        return false;
      }
    }
    _outNames = std::move(names);
    return true;
  }

  [[nodiscard]] bool Bytes(Value& _outValue) noexcept
  {
    std::uint32_t byteCount = 0;
    std::span<const std::uint8_t> bytes;
    if (!m_reader.ReadU32(byteCount) || byteCount > VALUE_BYTES_MAX || !m_reader.ReadBytes(byteCount, bytes))
    {
      return false;
    }
    _outValue.assign(bytes.begin(), bytes.end());
    return true;
  }

  CoreLibrary::ByteReader m_reader;
  ChangeId m_ownChange;
  std::uint64_t m_ownHeight;
  std::uint32_t m_number = 0;
};
} // namespace

ContentFault WriteContent(std::span<const MapOperation> _operations, std::vector<std::uint8_t>& _outBytes) noexcept
{
  if (_operations.empty())
  {
    return ContentFault::Malformed;
  }
  if (_operations.size() > CONTENT_OPERATIONS_MAX)
  {
    return ContentFault::TooLarge;
  }
  const OperationId first = IdOf(_operations.front().body);
  if (first.height == 0)
  {
    return ContentFault::NotOneChange;
  }
  ContentWriter writer(first.change, first.height);
  writer.U16(CONTENT_VERSION);
  writer.U32(static_cast<std::uint32_t>(_operations.size()));
  std::uint32_t number = 0;
  for (const MapOperation& operation : _operations)
  {
    writer.Operation(operation, number);
    ++number;
  }
  return writer.Finish(_outBytes);
}

ContentFault ReadContent(std::span<const std::uint8_t> _bytes, const ChangeId& _ownChange, std::uint64_t _ownHeight,
                         std::vector<MapOperation>& _outOperations) noexcept
{
  if (_bytes.size() > CONTENT_BYTES_MAX)
  {
    return ContentFault::TooLarge;
  }
  if (_ownHeight == 0)
  {
    return ContentFault::NotOneChange;
  }
  ContentReader reader(_bytes, _ownChange, _ownHeight);
  std::uint16_t version = 0;
  if (!reader.U16(version))
  {
    return ContentFault::Malformed;
  }
  if (version != CONTENT_VERSION)
  {
    return ContentFault::UnsupportedVersion;
  }
  std::uint32_t count = 0;
  if (!reader.Count(CONTENT_OPERATIONS_MAX, OPERATION_BYTES_MIN, count) || count == 0)
  {
    return ContentFault::Malformed;
  }
  std::vector<MapOperation> operations(count);
  for (std::uint32_t number = 0; number < count; ++number)
  {
    if (!reader.Operation(number, operations[number]))
    {
      return ContentFault::Malformed;
    }
  }
  if (!reader.IsAtEnd())
  {
    return ContentFault::Malformed;
  }
  _outOperations = std::move(operations);
  return ContentFault::None;
}

std::vector<ChangeId> ChangesWithoutHeight(std::span<const MapOperation> _operations) noexcept
{
  std::set<ChangeId> changes;
  for (const MapOperation& operation : _operations)
  {
    ForEachName(operation,
                [&](const OperationId& _name)
                {
                  if (_name.height == 0)
                  {
                    changes.insert(_name.change);
                  }
                });
  }
  return std::vector<ChangeId>(changes.begin(), changes.end());
}

bool SetHeights(std::span<MapOperation> _operations, const std::map<ChangeId, std::uint64_t>& _heights) noexcept
{
  // Asked first and changed after, so that a failure changes nothing.
  for (const ChangeId& change : ChangesWithoutHeight(_operations))
  {
    const auto height = _heights.find(change);
    if (height == _heights.end() || height->second == 0)
    {
      return false;
    }
  }
  for (MapOperation& operation : _operations)
  {
    ForEachName(operation,
                [&](OperationId& _name)
                {
                  if (_name.height == 0)
                  {
                    const auto height = _heights.find(_name.change);
                    if (height != _heights.end())
                    {
                      _name.height = height->second;
                    }
                  }
                });
  }
  return true;
}

} // namespace Neuron::Merge
