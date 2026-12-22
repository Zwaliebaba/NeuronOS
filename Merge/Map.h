// Merge/Map.h
//
// The map (ADR-048): keys to values and to nested objects. A key holds what a register holds, and each thing it holds
// is a value, a nested object or nothing. Putting a nested object creates it, and the object is named by the id of the
// put that created it. One `Map` holds the whole tree: itself and every object nested in it, at any depth.
#pragma once

#include "Merge/ApplyResult.h"
#include "Merge/Counter.h"
#include "Merge/HeldChanges.h"
#include "Merge/OperationId.h"
#include "Merge/Register.h"
#include "Merge/Sequence.h"
#include "Merge/Set.h"
#include "Merge/Value.h"
#include "Merge/WriteHistory.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <variant>
#include <vector>

namespace Neuron::Merge
{

/// The kinds of object a map's key can hold. The numbers are part of an operation's form and never change.
enum class ObjectKind : std::uint32_t
{
  Counter = 1,
  Register = 2,
  Set = 3,
  Map = 4,
  Sequence = 5
};

/// The object an operation on the map itself names. It is the id of no operation.
inline constexpr OperationId MAP_ROOT{};

/// What a put places under a key: nothing, which is how a key is removed, a value, or a new object of a kind.
using MapContent = std::variant<std::monostate, Value, ObjectKind>;

/// Whether two contents are the same. `==` on a variant may throw, and nothing here does (ADR-002).
struct SameMapContent
{
  [[nodiscard]] bool operator()(const MapContent& _left, const MapContent& _right) const noexcept;
};

/// Puts `content` under `key`, replacing the puts in `replaces` and everything in their past. `replaces` is what
/// `Unreplaced(map, key)` gave on the device that wrote.
struct MapPut
{
  OperationId id;
  Value key;
  MapContent content;
  std::vector<OperationId> replaces;

  [[nodiscard]] friend bool operator==(const MapPut& _left, const MapPut& _right) noexcept
  {
    return _left.id == _right.id && _left.key == _right.key && SameMapContent{}(_left.content, _right.content) &&
           _left.replaces == _right.replaces;
  }
};

using MapOperationBody = std::variant<MapPut, CounterAdd, RegisterWrite, SetAdd, SetRemove, SequenceInsert, SequenceRemove>;

/// An operation on the map, when `object` is `MAP_ROOT`, or on the object nested in it that the put `object` created.
struct MapOperation
{
  OperationId object;
  MapOperationBody body;
};

/// One thing a key shows. `id` is the put that placed it. With a `kind` it is a nested object, which `id` names, and
/// `value` is empty. Without one it is the plain value.
struct MapEntry
{
  OperationId id;
  std::optional<ObjectKind> kind;
  ValueView value;
};

class Map
{
public:
  Map();

  /// Any `ApplyResult`. An operation on an object that is not here yet is `Waiting`: it is kept, and applied when the
  /// put that creates the object arrives.
  [[nodiscard]] ApplyResult Apply(const MapOperation& _operation) noexcept;

  /// Whether the object is shown: the map itself always, a nested object where a put that is shown created it, in a
  /// map that is itself shown. Every reader below answers for an object that is not shown as for one that is not here.
  [[nodiscard]] bool IsShown(const OperationId& _object, const HeldChanges& _held) const noexcept;

  /// The keys of the map `_map` that show something, in the order of their bytes.
  [[nodiscard]] std::vector<ValueView> Keys(const OperationId& _map, const HeldChanges& _held) const noexcept;

  /// What `_key` shows in the map `_map`, in the order of the puts' ids: nothing when the key is not in the map, one
  /// entry as a rule, several when puts did not see each other.
  [[nodiscard]] std::vector<MapEntry> Entries(const OperationId& _map, ValueView _key, const HeldChanges& _held) const noexcept;

  /// What a new put under `_key` names: every put under it that no put there has replaced, held or not. This does not
  /// ask whether the map is shown.
  [[nodiscard]] std::vector<OperationId> Unreplaced(const OperationId& _map, ValueView _key) const noexcept;

  /// The nested object of that kind which the put `_object` created, or null when there is none or it is not shown.
  [[nodiscard]] const Counter* FindCounter(const OperationId& _object, const HeldChanges& _held) const noexcept;
  [[nodiscard]] const Register* FindRegister(const OperationId& _object, const HeldChanges& _held) const noexcept;
  [[nodiscard]] const Set* FindSet(const OperationId& _object, const HeldChanges& _held) const noexcept;
  [[nodiscard]] const Sequence* FindSequence(const OperationId& _object, const HeldChanges& _held) const noexcept;

  /// The operations in the map and in every object nested in it, and those still waiting for their object.
  [[nodiscard]] std::size_t OperationCount() const noexcept;
  [[nodiscard]] std::size_t WaitingCount() const noexcept;

private:
  /// One map's keys, the root's or a nested one's, each with the puts under it.
  struct MapState
  {
    std::map<Value, WriteHistory<MapContent, SameMapContent>> keys;
  };

  using State = std::variant<MapState, Counter, Register, Set, Sequence>;

  struct Object
  {
    /// The map the creating put was applied to, and the key it was put under. Unused for the root.
    OperationId parent;
    Value key;
    State state;
  };

  [[nodiscard]] static State MakeState(ObjectKind _kind) noexcept;
  [[nodiscard]] static ApplyResult ApplyToState(State& _state, const MapOperationBody& _body) noexcept;
  [[nodiscard]] static ApplyResult ApplyPut(MapState& _map, const MapPut& _put) noexcept;
  /// Applies `_body` to the object `_object`, which is here, and makes the object a put creates.
  [[nodiscard]] ApplyResult ApplyToObject(const OperationId& _object, const MapOperationBody& _body) noexcept;
  [[nodiscard]] const Object* FindShown(const OperationId& _object, const HeldChanges& _held) const noexcept;

  std::map<OperationId, Object> m_objects;
  /// By the object waited for, then by the operation's own id.
  std::map<OperationId, std::map<OperationId, MapOperationBody>> m_waiting;
};

} // namespace Neuron::Merge
