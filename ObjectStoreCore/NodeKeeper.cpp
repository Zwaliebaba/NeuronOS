// ObjectStoreCore/NodeKeeper.cpp
#include "pch.h"
#include "ObjectStoreCore/NodeKeeper.h"
#include "Encoding/NodeRecord.h"

#include <algorithm>
#include <span>
#include <variant>

namespace Neuron::ObjectStoreCore
{

namespace
{

using Encoding::NodeStatus;

/// Hands the variant's value to `_fn`, whatever its kind is. std::visit may throw, and nothing here does.
template <class Variant, class Fn, std::size_t... Kinds>
void ForKind(Variant& _variant, Fn&& _fn, std::index_sequence<Kinds...> /*_kinds*/) noexcept
{
  const auto apply = [&_fn](auto* _kind)
  {
    if (_kind != nullptr)
    {
      _fn(*_kind);
    }
  };
  (apply(std::get_if<Kinds>(&_variant)), ...);
}

/// The store an event is about, if it is about one.
[[nodiscard]] std::optional<Platform::StoreId> StoreOf(const Platform::Event& _event) noexcept
{
  std::optional<Platform::StoreId> store;
  ForKind(
    _event,
    [&store](const auto& _one)
    {
      if constexpr (requires { _one.store; })
      {
        store = _one.store;
      }
    },
    std::make_index_sequence<std::variant_size_v<Platform::Event>>{});
  return store;
}

/// The answer to a call that is not carried out, of the kind its call asks for.
[[nodiscard]] Encoding::NodeStoreAnswer Refusal(const Encoding::NodeStoreCall& _call, NodeStatus _status) noexcept
{
  struct Maker
  {
    NodeStatus status;
    Encoding::NodeStoreAnswer operator()(const Encoding::NodeStoreHave& _have) const
    {
      return Encoding::NodeHaveAnswer{.isThere = std::vector<bool>(_have.items.size(), false)};
    }
    Encoding::NodeStoreAnswer operator()(const Encoding::NodeStorePut&) const
    {
      return Encoding::NodePutAnswer{.status = status, .nextOffsetBytes = 0};
    }
    Encoding::NodeStoreAnswer operator()(const Encoding::NodeStoreGet&) const
    {
      return Encoding::NodeGetAnswer{.status = status, .itemBytes = 0, .bytes = {}};
    }
    Encoding::NodeStoreAnswer operator()(const Encoding::NodeStoreList&) const
    {
      return Encoding::NodeListAnswer{.status = status, .names = {}, .isLast = false};
    }
    Encoding::NodeStoreAnswer operator()(const Encoding::NodeStoreKeepLog&) const
    {
      return Encoding::NodeLogKept{.status = status};
    }
    Encoding::NodeStoreAnswer operator()(const Encoding::NodeStoreReadLog&) const
    {
      return Encoding::NodeLogReadAnswer{.status = status, .events = {}, .isLast = false};
    }
    Encoding::NodeStoreAnswer operator()(const Encoding::NodeStoreUsed&) const
    {
      return Encoding::NodeUsedAnswer{.status = status, .usedBytes = {}};
    }
  };
  Encoding::NodeStoreAnswer refusal;
  ForKind(
    _call, [&refusal, _status](const auto& _one) { refusal = Maker{_status}(_one); },
    std::make_index_sequence<std::variant_size_v<Encoding::NodeStoreCall>>{});
  return refusal;
}

} // namespace

NodeKeeper::NodeKeeper(Platform::Port& _port) noexcept
  : m_port(_port)
{
}

void NodeKeeper::Open() noexcept
{
  const auto store = m_port.OpenStore(Encoding::NODE_STORE_NAME);
  if (!store)
  {
    Fail(store.error());
    return;
  }
  m_store = *store;
}

void NodeKeeper::Fail(Platform::PortFault _fault) noexcept
{
  if (_fault == Platform::PortFault::Damaged)
  {
    // No start helps, and the object store beside it is whole: this goes on, and keeps nothing.
    m_isDamaged = true;
    m_store.reset();
    return;
  }
  if (!m_failure)
  {
    m_failure = _fault;
  }
}

bool NodeKeeper::Handle(const Platform::Event& _event) noexcept
{
  const auto store = StoreOf(_event);
  if (!store || !m_store || *store != *m_store)
  {
    return false;
  }
  if (const auto* read = std::get_if<Platform::RecordRead>(&_event))
  {
    if (!m_isOpen)
    {
      if (!m_index.TakeRecord(read->bytes, read->place))
      {
        Fail(Platform::PortFault::Damaged);
      }
    }
    else if (!m_askedPieces.empty())
    {
      const AskedPiece asked = m_askedPieces.front();
      m_askedPieces.pop_front();
      const auto record = Encoding::ReadNodeRecord(read->bytes);
      const auto* piece = record ? std::get_if<Encoding::NodeItemPiece>(&*record) : nullptr;
      if (piece == nullptr)
      {
        Fail(Platform::PortFault::Damaged); // the index named a record that is no piece
        Answer(asked.token, Encoding::NodeGetAnswer{.status = NodeStatus::Busy, .itemBytes = 0, .bytes = {}});
      }
      else
      {
        Answer(asked.token, Encoding::NodeGetAnswer{.status = NodeStatus::Done, .itemBytes = asked.itemBytes, .bytes = piece->bytes});
      }
    }
  }
  else if (const auto* refused = std::get_if<Platform::RecordRefused>(&_event))
  {
    if (!m_askedPieces.empty())
    {
      Answer(m_askedPieces.front().token, Encoding::NodeGetAnswer{.status = NodeStatus::Busy, .itemBytes = 0, .bytes = {}});
      m_askedPieces.pop_front();
    }
    Fail(refused->fault);
  }
  else if (const auto* opened = std::get_if<Platform::StoreOpened>(&_event))
  {
    m_isOpen = true;
    m_writtenCount = m_durableCount = opened->recordCount;
  }
  else if (const auto* durable = std::get_if<Platform::StoreDurable>(&_event))
  {
    m_durableCount = durable->recordCount;
    m_isFlushing = false;
  }
  else if (std::holds_alternative<Platform::StoreWritable>(_event))
  {
    m_isFull = false;
  }
  else if (const auto* failed = std::get_if<Platform::StoreFailed>(&_event))
  {
    m_store.reset();
    Fail(failed->fault);
  }
  return true;
}

void NodeKeeper::Serve(std::uint64_t _token, Encoding::NodeStoreCall&& _call) noexcept
{
  if (m_isDamaged || m_failure || m_calls.size() >= NODE_CALLS_WAITING_MAX)
  {
    m_answers.push_back({.token = _token, .receipt = 0, .answer = Refusal(_call, NodeStatus::Busy)});
    return;
  }
  if (!m_store)
  {
    Open();
  }
  m_calls.emplace_back(_token, std::move(_call));
}

void NodeKeeper::Turn() noexcept
{
  WriteWaiting();
  // One after another, and none while records of the one before it are not with the port: so each finds in the index
  // everything that was taken before it.
  while (!m_calls.empty() && m_isOpen && m_waiting.empty() && !m_failure && !m_isDamaged)
  {
    auto& [token, call] = m_calls.front();
    if (!CarryOut(token, call))
    {
      break;
    }
    m_calls.pop_front();
    WriteWaiting();
  }
  if (m_isDamaged || m_failure)
  {
    for (auto& [token, call] : std::exchange(m_calls, {}))
    {
      m_answers.push_back({.token = token, .receipt = 0, .answer = Refusal(call, NodeStatus::Busy)});
    }
  }
}

bool NodeKeeper::CarryOut(std::uint64_t _token, Encoding::NodeStoreCall& _call) noexcept
{
  if (const auto* have = std::get_if<Encoding::NodeStoreHave>(&_call))
  {
    Answer(_token, Have(*have));
  }
  else if (auto* put = std::get_if<Encoding::NodeStorePut>(&_call))
  {
    Answer(_token, Put(*put));
  }
  else if (const auto* get = std::get_if<Encoding::NodeStoreGet>(&_call))
  {
    const NodeHeldItem* held = m_index.FindItem(get->holding, get->get.item);
    const std::size_t piece = get->get.offsetBytes / Encoding::NODE_PIECE_BYTES_MAX;
    if (held == nullptr || (get->sender && !NodeIndex::WasSentBy(*held, *get->sender)) || piece >= held->pieces.size())
    {
      Answer(_token, Encoding::NodeGetAnswer{.status = NodeStatus::NotThere, .itemBytes = 0, .bytes = {}});
      return true;
    }
    if (!m_store)
    {
      return false;
    }
    const auto asked = m_port.ReadRecord(*m_store, held->pieces[piece]);
    if (!asked)
    {
      if (asked.error() != Platform::PortFault::Full)
      {
        Fail(asked.error());
      }
      return false; // the next piece that arrives makes room
    }
    m_askedPieces.push_back({.token = _token, .itemBytes = held->itemBytes});
  }
  else if (const auto* list = std::get_if<Encoding::NodeStoreList>(&_call))
  {
    Answer(_token, List(*list));
  }
  else if (const auto* keep = std::get_if<Encoding::NodeStoreKeepLog>(&_call))
  {
    Answer(_token, KeepLog(*keep));
  }
  else if (const auto* read = std::get_if<Encoding::NodeStoreReadLog>(&_call))
  {
    Answer(_token, ReadLog(*read));
  }
  else if (const auto* used = std::get_if<Encoding::NodeStoreUsed>(&_call))
  {
    Encoding::NodeUsedAnswer answer{.status = NodeStatus::Done, .usedBytes = {}};
    for (const Crypto::Hash256& sender : used->senders)
    {
      answer.usedBytes.push_back(m_index.UsedBytes(used->holding, sender));
    }
    Answer(_token, std::move(answer));
  }
  return true;
}

Encoding::NodeHaveAnswer NodeKeeper::Have(const Encoding::NodeStoreHave& _have) const noexcept
{
  Encoding::NodeHaveAnswer answer;
  answer.isThere.reserve(_have.items.size());
  for (const Encoding::NodeItemName& item : _have.items)
  {
    const NodeHeldItem* held = m_index.FindItem(_have.holding, item);
    answer.isThere.push_back(held != nullptr && NodeIndex::WasSentBy(*held, _have.sender));
  }
  return answer;
}

bool NodeKeeper::HasRoom(const Encoding::NodeStorePut& _put, const NodeHeldItem* _held) const noexcept
{
  // Room for the whole item is asked whether or not it is here already: otherwise the answer would tell a machine that
  // another one sent it. What it is charged afterwards is less when it was (NodeIndex::TakeSent).
  static_cast<void>(_held);
  const std::uint64_t cost = NODE_ITEM_ENTRY_BYTES + _put.put.itemBytes;
  const std::uint64_t used = m_index.UsedBytes(_put.holding, _put.sender);
  return used <= _put.roomBytes && cost <= _put.roomBytes - used && m_index.HasRoomForHolding(_put.holding) &&
         m_index.HasRoomForItem(_put.sender);
}

void NodeKeeper::DropAssembly(const AssemblyKey& _key) noexcept
{
  if (const auto found = m_assemblies.find(_key); found != m_assemblies.end())
  {
    m_assemblyBytes -= std::min<std::uint64_t>(m_assemblyBytes, found->second.bytes.size());
    m_assemblies.erase(found);
  }
}

bool NodeKeeper::MakeRoom(const AssemblyKey& _key, std::size_t _bytes) noexcept
{
  // An item that was begun and left makes way, the one that was silent longest first. One that is still coming does
  // not: its machine would begin again, and with enough of them none would ever end.
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  const auto isShort = [this, _bytes]
  { return _bytes == 0 ? m_assemblies.size() >= NODE_ASSEMBLIES_MAX : m_assemblyBytes + _bytes > NODE_ASSEMBLY_BYTES_MAX; };
  while (isShort())
  {
    auto silent = m_assemblies.end();
    for (auto assembly = m_assemblies.begin(); assembly != m_assemblies.end(); ++assembly)
    {
      if (assembly->first != _key && (silent == m_assemblies.end() || assembly->second.heardNanoseconds < silent->second.heardNanoseconds))
      {
        silent = assembly;
      }
    }
    if (silent == m_assemblies.end() || now - silent->second.heardNanoseconds < NODE_ASSEMBLY_SILENT_NANOSECONDS)
    {
      return false;
    }
    DropAssembly(silent->first);
  }
  return true;
}

Encoding::NodePutAnswer NodeKeeper::Put(Encoding::NodeStorePut& _put) noexcept
{
  const AssemblyKey key{_put.holding, _put.sender};
  const Encoding::NodePut& put = _put.put;
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  const NodeHeldItem* held = m_index.FindItem(_put.holding, put.item);
  if (put.offsetBytes == 0)
  {
    DropAssembly(key); // a first piece ends what this machine had begun
    if (held != nullptr && NodeIndex::WasSentBy(*held, _put.sender))
    {
      // It is here and this machine sent it: nothing more is needed, whatever the size it now says.
      return {.status = NodeStatus::Done, .nextOffsetBytes = held->itemBytes};
    }
    if (!HasRoom(_put, held))
    {
      return {.status = NodeStatus::NoRoom, .nextOffsetBytes = 0};
    }
    if (m_assemblies.size() >= NODE_ASSEMBLIES_MAX && !MakeRoom(key, 0))
    {
      return {.status = NodeStatus::Busy, .nextOffsetBytes = 0};
    }
    m_assemblies[key] = Assembly{.item = put.item, .itemBytes = put.itemBytes, .bytes = {}, .heardNanoseconds = now};
  }
  const auto found = m_assemblies.find(key);
  if (found == m_assemblies.end() || found->second.item != put.item || found->second.itemBytes != put.itemBytes ||
      found->second.bytes.size() != put.offsetBytes || put.bytes.size() > put.itemBytes - put.offsetBytes)
  {
    // Where its next piece is due, so that it can go on there. Zero where nothing was begun.
    const bool isSame = found != m_assemblies.end() && found->second.item == put.item && found->second.itemBytes == put.itemBytes;
    return {.status = NodeStatus::OutOfPlace, .nextOffsetBytes = isSame ? static_cast<std::uint32_t>(found->second.bytes.size()) : 0};
  }
  // Room is counted by what has come, and not by the size a machine names: naming costs nothing.
  if (!MakeRoom(key, put.bytes.size()))
  {
    return {.status = NodeStatus::Busy, .nextOffsetBytes = put.offsetBytes};
  }
  Assembly& assembly = found->second;
  assembly.heardNanoseconds = now;
  assembly.bytes.insert(assembly.bytes.end(), put.bytes.begin(), put.bytes.end());
  m_assemblyBytes += put.bytes.size();
  if (assembly.bytes.size() < assembly.itemBytes)
  {
    return {.status = NodeStatus::Done, .nextOffsetBytes = static_cast<std::uint32_t>(assembly.bytes.size())};
  }
  Assembly whole = std::move(assembly);
  DropAssembly(key);
  return Keep(key, _put, std::move(whole));
}

Encoding::NodePutAnswer NodeKeeper::Keep(const AssemblyKey& _key, const Encoding::NodeStorePut& _put, Assembly&& _assembly) noexcept
{
  if (Encoding::NameOfNodeItem(_assembly.item.kind, _assembly.bytes) != _assembly.item.name)
  {
    return {.status = NodeStatus::WrongName, .nextOffsetBytes = 0};
  }
  const NodeHeldItem* held = m_index.FindItem(_key.first, _assembly.item);
  if (held != nullptr && held->itemBytes != _assembly.itemBytes)
  {
    return {.status = NodeStatus::WrongName, .nextOffsetBytes = 0}; // two items of one name are one item
  }
  // Room is asked again: another item of this machine's may have been kept since the first piece.
  if (!HasRoom(_put, held))
  {
    return {.status = NodeStatus::NoRoom, .nextOffsetBytes = 0};
  }
  if (held == nullptr)
  {
    const std::span<const std::uint8_t> bytes = _assembly.bytes;
    for (std::size_t offset = 0; offset < bytes.size(); offset += Encoding::NODE_PIECE_BYTES_MAX)
    {
      const auto piece = bytes.subspan(offset, std::min(Encoding::NODE_PIECE_BYTES_MAX, bytes.size() - offset));
      Queue(Encoding::NodeItemPiece{.holding = _key.first,
                                    .item = _assembly.item,
                                    .itemBytes = _assembly.itemBytes,
                                    .offsetBytes = static_cast<std::uint32_t>(offset),
                                    .bytes = {piece.begin(), piece.end()}});
    }
  }
  Queue(Encoding::NodeItemSent{.holding = _key.first, .sender = _key.second, .item = _assembly.item});
  return {.status = NodeStatus::Done, .nextOffsetBytes = _assembly.itemBytes};
}

Encoding::NodeListAnswer NodeKeeper::List(const Encoding::NodeStoreList& _list) const noexcept
{
  Encoding::NodeListAnswer answer{.status = NodeStatus::Done, .names = {}, .isLast = true};
  const NodeHolding* holding = m_index.FindHolding(_list.holding);
  if (holding == nullptr)
  {
    return answer;
  }
  const Encoding::NodeItemKind kind = _list.list.kind;
  auto next = _list.list.after ? holding->items.upper_bound({.kind = kind, .name = *_list.list.after})
                               : holding->items.lower_bound({.kind = kind, .name = {}});
  for (; next != holding->items.end() && next->first.kind == kind; ++next)
  {
    if (next->second.senders.empty())
    {
      continue; // a crash cut it off before anyone had sent it whole
    }
    if (answer.names.size() == Encoding::NODE_LISTED_NAMES_MAX)
    {
      answer.isLast = false;
      break;
    }
    answer.names.push_back(next->first.name);
  }
  return answer;
}

Encoding::NodeLogKept NodeKeeper::KeepLog(const Encoding::NodeStoreKeepLog& _keep) noexcept
{
  if (!m_index.HasRoomForHolding(_keep.holding) || !m_index.HasRoomForEvents(_keep.holding, _keep.events, _keep.layers, _keep.dropped))
  {
    return {.status = NodeStatus::NoRoom};
  }
  // The drop first, so that after a start too the log is never larger than its room.
  const bool isDropping = !_keep.dropped.empty() && m_index.FindHolding(_keep.holding) != nullptr;
  if (isDropping)
  {
    Queue(Encoding::NodeLogDrop{.holding = _keep.holding, .names = _keep.dropped});
  }
  for (std::size_t index = 0; index < _keep.events.size(); ++index)
  {
    Queue(Encoding::NodeLogEvent{.holding = _keep.holding, .event = _keep.events[index], .layer = _keep.layers[index]});
  }
  return {.status = NodeStatus::Done};
}

Encoding::NodeLogReadAnswer NodeKeeper::ReadLog(const Encoding::NodeStoreReadLog& _read) const noexcept
{
  Encoding::NodeLogReadAnswer answer{.status = NodeStatus::Done, .events = {}, .isLast = true};
  const NodeHolding* holding = m_index.FindHolding(_read.holding);
  if (holding == nullptr)
  {
    return _read.after ? Encoding::NodeLogReadAnswer{.status = NodeStatus::NotThere, .events = {}, .isLast = false} : answer;
  }
  std::size_t index = 0;
  if (_read.after)
  {
    const auto after = std::ranges::find(holding->log, *_read.after, &NodeHeldEvent::name);
    if (after == holding->log.end())
    {
      // It was dropped since. From where to go on can't be said, so the reader begins again.
      return {.status = NodeStatus::NotThere, .events = {}, .isLast = false};
    }
    index = static_cast<std::size_t>(after - holding->log.begin()) + 1;
  }
  std::size_t bytes = 0;
  for (; index < holding->log.size(); ++index)
  {
    const Encoding::SignedRecord& event = holding->log[index].event;
    const std::size_t eventBytes = event.record.size() + event.signatures.size();
    if (!answer.events.empty() && (bytes + eventBytes > NODE_LOG_ANSWER_BYTES_MAX || answer.events.size() == Encoding::NODE_EVENTS_MAX))
    {
      answer.isLast = false;
      break;
    }
    bytes += eventBytes;
    answer.events.push_back(event);
  }
  return answer;
}

void NodeKeeper::Queue(const Encoding::NodeRecord& _record) noexcept
{
  auto bytes = Encoding::WriteNodeRecord(_record);
  if (!bytes)
  {
    Fail(Platform::PortFault::Invalid); // nothing is queued that its own writer refuses
    return;
  }
  m_waiting.push_back(std::move(*bytes));
}

void NodeKeeper::Answer(std::uint64_t _token, Encoding::NodeStoreAnswer&& _answer) noexcept
{
  // Whatever was queued by now is what it rests on.
  m_answers.push_back({.token = _token, .receipt = m_writtenCount + m_waiting.size(), .answer = std::move(_answer)});
}

void NodeKeeper::WriteWaiting() noexcept
{
  if (m_failure || m_isDamaged || !m_isOpen || !m_store)
  {
    return;
  }
  while (!m_waiting.empty() && !m_isFull)
  {
    const auto written = m_port.Append(*m_store, m_waiting.front());
    if (written)
    {
      ++m_writtenCount;
      if (!m_index.TakeRecord(m_waiting.front(), *written))
      {
        Fail(Platform::PortFault::Invalid); // what was queued fits what is there
        return;
      }
      m_waiting.pop_front();
    }
    else if (written.error() == Platform::PortFault::Full)
    {
      m_isFull = true;
    }
    else
    {
      Fail(written.error());
      return;
    }
  }
  if (!m_isFlushing && m_durableCount < m_writtenCount)
  {
    if (const auto asked = m_port.Flush(*m_store); !asked)
    {
      Fail(asked.error());
      return;
    }
    m_isFlushing = true;
  }
}

std::vector<NodeKeeper::Served> NodeKeeper::TakeServed() noexcept
{
  std::vector<Served> served;
  while (!m_answers.empty() && (m_answers.front().receipt <= m_durableCount || m_isDamaged))
  {
    served.push_back({.token = m_answers.front().token, .answer = std::move(m_answers.front().answer)});
    m_answers.pop_front();
  }
  return served;
}

const std::optional<Platform::PortFault>& NodeKeeper::Failure() const noexcept
{
  return m_failure;
}

const NodeIndex& NodeKeeper::Index() const noexcept
{
  return m_index;
}

} // namespace Neuron::ObjectStoreCore
