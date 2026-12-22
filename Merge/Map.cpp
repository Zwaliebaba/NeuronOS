// Merge/Map.cpp
#include "pch.h"
#include "Merge/Map.h"

#include <algorithm>
#include <utility>

namespace Neuron::Merge
{

namespace
{
// A variant is asked with std::get_if throughout, never std::visit or std::get: those report a variant without a
// value by throwing, and nothing here throws (ADR-002).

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
  // A variant without a value: height 0, which every rule refuses.
  return OperationId{};
}

[[nodiscard]] bool IsKind(ObjectKind _kind) noexcept
{
  switch (_kind)
  {
  case ObjectKind::Counter:
  case ObjectKind::Register:
  case ObjectKind::Set:
  case ObjectKind::Map:
  case ObjectKind::Sequence:
    return true;
  }
  return false;
}

/// The kind of object an operation is for.
[[nodiscard]] ObjectKind KindFor(const MapOperationBody& _body) noexcept
{
  if (std::holds_alternative<CounterAdd>(_body))
  {
    return ObjectKind::Counter;
  }
  if (std::holds_alternative<RegisterWrite>(_body))
  {
    return ObjectKind::Register;
  }
  if (std::holds_alternative<SetAdd>(_body) || std::holds_alternative<SetRemove>(_body))
  {
    return ObjectKind::Set;
  }
  if (std::holds_alternative<SequenceInsert>(_body) || std::holds_alternative<SequenceRemove>(_body))
  {
    return ObjectKind::Sequence;
  }
  return ObjectKind::Map;
}

/// Whether two operations are the same, alternative by alternative.
template <typename Operation> [[nodiscard]] bool IsSameAs(const MapOperationBody& _left, const MapOperationBody& _right) noexcept
{
  const Operation* left = std::get_if<Operation>(&_left);
  const Operation* right = std::get_if<Operation>(&_right);
  return left != nullptr && right != nullptr && *left == *right;
}

[[nodiscard]] bool IsSame(const MapOperationBody& _left, const MapOperationBody& _right) noexcept
{
  return IsSameAs<MapPut>(_left, _right) || IsSameAs<CounterAdd>(_left, _right) || IsSameAs<RegisterWrite>(_left, _right) ||
         IsSameAs<SetAdd>(_left, _right) || IsSameAs<SetRemove>(_left, _right) || IsSameAs<SequenceInsert>(_left, _right) ||
         IsSameAs<SequenceRemove>(_left, _right);
}

/// The put in `_body` when it is one that creates an object, with the kind it creates.
[[nodiscard]] const MapPut* CreatingPut(const MapOperationBody& _body) noexcept
{
  const MapPut* put = std::get_if<MapPut>(&_body);
  return put != nullptr && std::holds_alternative<ObjectKind>(put->content) ? put : nullptr;
}
} // namespace

bool SameMapContent::operator()(const MapContent& _left, const MapContent& _right) const noexcept
{
  if (_left.index() != _right.index())
  {
    return false;
  }
  if (const Value* left = std::get_if<Value>(&_left))
  {
    const Value* right = std::get_if<Value>(&_right);
    return right != nullptr && *left == *right;
  }
  if (const ObjectKind* left = std::get_if<ObjectKind>(&_left))
  {
    const ObjectKind* right = std::get_if<ObjectKind>(&_right);
    return right != nullptr && *left == *right;
  }
  return true;
}

Map::Map()
{
  m_objects.emplace(MAP_ROOT, Object{MAP_ROOT, Value{}, MapState{}});
}

Map::State Map::MakeState(ObjectKind _kind) noexcept
{
  switch (_kind)
  {
  case ObjectKind::Counter:
    return Counter{};
  case ObjectKind::Register:
    return Register{};
  case ObjectKind::Set:
    return Set{};
  case ObjectKind::Sequence:
    return Sequence{};
  case ObjectKind::Map:
    break;
  }
  return MapState{};
}

ApplyResult Map::ApplyPut(MapState& _map, const MapPut& _put) noexcept
{
  // Everything a put can be refused for is asked here, before the key is given a history: a refused put leaves no
  // trace, not even an empty key.
  if (_put.id.height == 0 || _put.key.size() > VALUE_BYTES_MAX || !MayNameAll(_put.id, _put.replaces))
  {
    return ApplyResult::Refused;
  }
  if (const Value* value = std::get_if<Value>(&_put.content); value != nullptr && value->size() > VALUE_BYTES_MAX)
  {
    return ApplyResult::Refused;
  }
  if (const ObjectKind* kind = std::get_if<ObjectKind>(&_put.content); kind != nullptr && !IsKind(*kind))
  {
    return ApplyResult::Refused;
  }
  return _map.keys[_put.key].Apply(_put.id, _put.content, _put.replaces);
}

ApplyResult Map::ApplyToState(State& _state, const MapOperationBody& _body) noexcept
{
  if (const MapPut* put = std::get_if<MapPut>(&_body))
  {
    MapState* target = std::get_if<MapState>(&_state);
    return target == nullptr ? ApplyResult::WrongKind : ApplyPut(*target, *put);
  }
  if (const CounterAdd* add = std::get_if<CounterAdd>(&_body))
  {
    Counter* target = std::get_if<Counter>(&_state);
    return target == nullptr ? ApplyResult::WrongKind : target->Apply(*add);
  }
  if (const RegisterWrite* write = std::get_if<RegisterWrite>(&_body))
  {
    Register* target = std::get_if<Register>(&_state);
    return target == nullptr ? ApplyResult::WrongKind : target->Apply(*write);
  }
  if (const SetAdd* add = std::get_if<SetAdd>(&_body))
  {
    Set* target = std::get_if<Set>(&_state);
    return target == nullptr ? ApplyResult::WrongKind : target->Apply(*add);
  }
  if (const SetRemove* remove = std::get_if<SetRemove>(&_body))
  {
    Set* target = std::get_if<Set>(&_state);
    return target == nullptr ? ApplyResult::WrongKind : target->Apply(*remove);
  }
  if (const SequenceInsert* insert = std::get_if<SequenceInsert>(&_body))
  {
    Sequence* target = std::get_if<Sequence>(&_state);
    return target == nullptr ? ApplyResult::WrongKind : target->Apply(*insert);
  }
  if (const SequenceRemove* remove = std::get_if<SequenceRemove>(&_body))
  {
    Sequence* target = std::get_if<Sequence>(&_state);
    return target == nullptr ? ApplyResult::WrongKind : target->Apply(*remove);
  }
  return ApplyResult::Refused;
}

ApplyResult Map::ApplyToObject(const OperationId& _object, const MapOperationBody& _body) noexcept
{
  const auto object = m_objects.find(_object);
  if (object == m_objects.end())
  {
    return ApplyResult::Waiting;
  }
  const MapPut* creatingPut = CreatingPut(_body);
  if (creatingPut != nullptr)
  {
    // An object this put would create is here already. Unless it came from this very put, in this map and under
    // this key, one id was handed over with two contents.
    const auto existing = m_objects.find(creatingPut->id);
    if (existing != m_objects.end() && (existing->second.parent != _object || existing->second.key != creatingPut->key))
    {
      return ApplyResult::Mismatch;
    }
  }
  const ApplyResult result = ApplyToState(object->second.state, _body);
  if (result == ApplyResult::Applied && creatingPut != nullptr)
  {
    if (const ObjectKind* kind = std::get_if<ObjectKind>(&creatingPut->content))
    {
      m_objects.emplace(creatingPut->id, Object{_object, creatingPut->key, MakeState(*kind)});
    }
  }
  return result;
}

ApplyResult Map::Apply(const MapOperation& _operation) noexcept
{
  const OperationId id = IdOf(_operation.body);
  // An operation names its object as it names anything: backwards. Height 0 is the root's alone.
  if (_operation.object != MAP_ROOT && (_operation.object.height == 0 || !MayName(id, _operation.object)))
  {
    return ApplyResult::Refused;
  }
  // What the operation alone can be refused for is asked of an empty object of its kind, so that the answer does not
  // wait for the object and nothing that every device refuses is kept.
  State scratch = MakeState(KindFor(_operation.body));
  if (ApplyToState(scratch, _operation.body) == ApplyResult::Refused)
  {
    return ApplyResult::Refused;
  }

  if (!m_objects.contains(_operation.object))
  {
    const auto [position, inserted] = m_waiting[_operation.object].try_emplace(id, _operation.body);
    return inserted || IsSame(position->second, _operation.body) ? ApplyResult::Waiting : ApplyResult::Mismatch;
  }

  const ApplyResult result = ApplyToObject(_operation.object, _operation.body);
  if (result != ApplyResult::Applied || CreatingPut(_operation.body) == nullptr)
  {
    return result;
  }

  // A new object: apply what waited for it, and what waited for the objects those create, from a list and not by a
  // function that calls itself, because nothing bounds how deep maps nest.
  std::vector<OperationId> created{id};
  while (!created.empty())
  {
    const OperationId object = created.back();
    created.pop_back();
    const auto waiting = m_waiting.find(object);
    if (waiting == m_waiting.end())
    {
      continue;
    }
    const std::map<OperationId, MapOperationBody> bodies = std::move(waiting->second);
    m_waiting.erase(waiting);
    for (const auto& [waitingId, body] : bodies)
    {
      // An operation of the wrong kind for its object ends here, with no effect.
      if (ApplyToObject(object, body) == ApplyResult::Applied && CreatingPut(body) != nullptr)
      {
        created.push_back(waitingId);
      }
    }
  }
  return ApplyResult::Applied;
}

const Map::Object* Map::FindShown(const OperationId& _object, const HeldChanges& _held) const noexcept
{
  const auto found = m_objects.find(_object);
  if (found == m_objects.end())
  {
    return nullptr;
  }
  // Up from the object to the root: at each step the put that created the object must be shown under its key. A
  // parent's id is behind its child's, so the walk ends.
  OperationId current = _object;
  const Object* object = &found->second;
  while (current != MAP_ROOT)
  {
    const auto parent = m_objects.find(object->parent);
    if (parent == m_objects.end())
    {
      return nullptr;
    }
    const MapState* map = std::get_if<MapState>(&parent->second.state);
    if (map == nullptr)
    {
      return nullptr;
    }
    const auto history = map->keys.find(object->key);
    if (history == map->keys.end())
    {
      return nullptr;
    }
    const std::vector<OperationId> shown = history->second.Shown(_held);
    if (!std::binary_search(shown.begin(), shown.end(), current))
    {
      return nullptr;
    }
    current = object->parent;
    object = &parent->second;
  }
  return &found->second;
}

bool Map::IsShown(const OperationId& _object, const HeldChanges& _held) const noexcept
{
  return FindShown(_object, _held) != nullptr;
}

std::vector<ValueView> Map::Keys(const OperationId& _map, const HeldChanges& _held) const noexcept
{
  std::vector<ValueView> keys;
  const Object* object = FindShown(_map, _held);
  const MapState* map = object == nullptr ? nullptr : std::get_if<MapState>(&object->state);
  if (map == nullptr)
  {
    return keys;
  }
  for (const auto& [key, history] : map->keys)
  {
    for (const OperationId& id : history.Shown(_held))
    {
      const MapContent* content = history.Find(id);
      if (content != nullptr && !std::holds_alternative<std::monostate>(*content))
      {
        keys.emplace_back(key);
        break;
      }
    }
  }
  return keys;
}

std::vector<MapEntry> Map::Entries(const OperationId& _map, ValueView _key, const HeldChanges& _held) const noexcept
{
  std::vector<MapEntry> entries;
  const Object* object = FindShown(_map, _held);
  const MapState* map = object == nullptr ? nullptr : std::get_if<MapState>(&object->state);
  if (map == nullptr)
  {
    return entries;
  }
  const auto history = map->keys.find(Value(_key.begin(), _key.end()));
  if (history == map->keys.end())
  {
    return entries;
  }
  for (const OperationId& id : history->second.Shown(_held))
  {
    const MapContent* content = history->second.Find(id);
    if (content == nullptr)
    {
      continue;
    }
    if (const Value* value = std::get_if<Value>(content))
    {
      entries.push_back(MapEntry{id, std::nullopt, ValueView(*value)});
    }
    else if (const ObjectKind* kind = std::get_if<ObjectKind>(content))
    {
      entries.push_back(MapEntry{id, *kind, ValueView{}});
    }
  }
  return entries;
}

std::vector<OperationId> Map::Unreplaced(const OperationId& _map, ValueView _key) const noexcept
{
  const auto object = m_objects.find(_map);
  const MapState* map = object == m_objects.end() ? nullptr : std::get_if<MapState>(&object->second.state);
  if (map == nullptr)
  {
    return {};
  }
  const auto history = map->keys.find(Value(_key.begin(), _key.end()));
  return history == map->keys.end() ? std::vector<OperationId>{} : history->second.Unreplaced();
}

const Counter* Map::FindCounter(const OperationId& _object, const HeldChanges& _held) const noexcept
{
  const Object* object = FindShown(_object, _held);
  return object == nullptr ? nullptr : std::get_if<Counter>(&object->state);
}

const Register* Map::FindRegister(const OperationId& _object, const HeldChanges& _held) const noexcept
{
  const Object* object = FindShown(_object, _held);
  return object == nullptr ? nullptr : std::get_if<Register>(&object->state);
}

const Set* Map::FindSet(const OperationId& _object, const HeldChanges& _held) const noexcept
{
  const Object* object = FindShown(_object, _held);
  return object == nullptr ? nullptr : std::get_if<Set>(&object->state);
}

const Sequence* Map::FindSequence(const OperationId& _object, const HeldChanges& _held) const noexcept
{
  const Object* object = FindShown(_object, _held);
  return object == nullptr ? nullptr : std::get_if<Sequence>(&object->state);
}

std::size_t Map::OperationCount() const noexcept
{
  std::size_t count = WaitingCount();
  for (const auto& [id, object] : m_objects)
  {
    if (const MapState* map = std::get_if<MapState>(&object.state))
    {
      for (const auto& [key, history] : map->keys)
      {
        count += history.Count();
      }
    }
    else if (const Counter* counter = std::get_if<Counter>(&object.state))
    {
      count += counter->OperationCount();
    }
    else if (const Register* target = std::get_if<Register>(&object.state))
    {
      count += target->OperationCount();
    }
    else if (const Set* set = std::get_if<Set>(&object.state))
    {
      count += set->OperationCount();
    }
    else if (const Sequence* sequence = std::get_if<Sequence>(&object.state))
    {
      count += sequence->OperationCount();
    }
  }
  return count;
}

std::size_t Map::WaitingCount() const noexcept
{
  std::size_t count = 0;
  for (const auto& [object, bodies] : m_waiting)
  {
    count += bodies.size();
  }
  return count;
}

} // namespace Neuron::Merge
