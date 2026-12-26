// Tools/FixtureCore/StandInScript.cpp
#include "pch.h"
#include "Tools/FixtureCore/StandInScript.h"
#include "Crypto/HashKind.h"
#include "Crypto/KeyWrap.h"
#include "Crypto/SigningKey.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/Keys.h"
#include "Encoding/StoreRecord.h"
#include "Platform/Event.h"

#include <algorithm>
#include <expected>
#include <functional>
#include <string_view>
#include <utility>
#include <variant>

namespace Neuron::FixtureCore
{

namespace
{

constexpr std::uint32_t ED25519 = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519);
constexpr std::uint8_t SCRIPT_VERSION = 1;
/// What a node gives the center to fill.
constexpr std::uint64_t ROOM_BYTES = std::uint64_t{64} << 20u;

[[nodiscard]] Encoding::KeyGroup SigningGroup(const Crypto::Hash256& _secret) noexcept
{
  const Crypto::SigningKey key(_secret);
  const Crypto::PublicKeyView view = key.PublicKey();
  Encoding::KeyGroup group;
  group.keys.push_back({.algorithm = ED25519, .bytes = {view.bytes.begin(), view.bytes.end()}});
  return group;
}

[[nodiscard]] std::string_view SigningPurpose(StandInRole _node) noexcept
{
  return _node == StandInRole::BackupNode ? "backup node signing key" : "checkpoint node signing key";
}

[[nodiscard]] std::string_view UnwrappingPurpose(StandInRole _node) noexcept
{
  return _node == StandInRole::BackupNode ? "backup node unwrapping key" : "checkpoint node unwrapping key";
}

[[nodiscard]] bool IsNode(StandInRole _role) noexcept
{
  return _role == StandInRole::BackupNode || _role == StandInRole::CheckpointNode;
}

/// Opens the object store, hands every record it holds to `_look`, and appends `_record`, if there is one, once all are
/// read. It returns once that is durable.
[[nodiscard]] std::expected<void, FixtureFault> ReadAndAppend(Platform::Port& _port,
                                                              const std::function<void(std::span<const std::uint8_t>)>& _look,
                                                              std::span<const std::uint8_t> _record,
                                                              std::uint64_t _timeoutNanoseconds) noexcept
{
  const auto store = _port.OpenStore(Encoding::OBJECT_STORE_NAME);
  if (!store)
  {
    return std::unexpected(FixtureFault::StoreNotWritten);
  }
  const auto fail = [&](FixtureFault _fault) noexcept
  {
    _port.CloseStore(*store);
    return std::unexpected(_fault);
  };
  std::uint64_t durableAt = 0;
  while (true)
  {
    const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + _timeoutNanoseconds);
    if (const auto* read = std::get_if<Platform::RecordRead>(&event))
    {
      _look(read->bytes);
    }
    else if (const auto* opened = std::get_if<Platform::StoreOpened>(&event))
    {
      if (_record.empty())
      {
        _port.CloseStore(*store);
        return {};
      }
      durableAt = opened->recordCount + 1;
      if (!_port.Append(*store, _record).has_value() || !_port.Flush(*store).has_value())
      {
        return fail(FixtureFault::StoreNotWritten);
      }
    }
    else if (const auto* durable = std::get_if<Platform::StoreDurable>(&event))
    {
      if (durableAt != 0 && durable->recordCount >= durableAt)
      {
        _port.CloseStore(*store);
        return {};
      }
    }
    else if (std::holds_alternative<Platform::StoreFailed>(event))
    {
      return std::unexpected(FixtureFault::StoreNotWritten); // a store that failed is closed already
    }
    else if (std::holds_alternative<Platform::TimedOut>(event) || std::holds_alternative<Platform::StopAsked>(event))
    {
      return fail(FixtureFault::StoreNotWritten);
    }
  }
}

} // namespace

std::expected<StandInScript, FixtureFault> MakeStandInScript(const StandInInput& _input) noexcept
{
  StandInScript script{.role = _input.role, .seed = _input.seed, .requests = {}};
  bool isWritten = true;
  const auto ask = [&](const Encoding::BackupRequest& _request) noexcept
  {
    auto bytes = Encoding::WriteBackupRequest(_request);
    isWritten = isWritten && bytes.has_value();
    script.requests.push_back(std::move(bytes).value_or(std::vector<std::uint8_t>{}));
  };
  if (IsNode(_input.role))
  {
    ask(Encoding::AskServeMachine{
      {.keys = SigningGroup(FixtureSecret(_input.seed, "center device key")),
       .holding = _input.identity,
       .right = _input.role == StandInRole::BackupNode ? Encoding::MachineRight::Store : Encoding::MachineRight::Checkpoint,
       .roomBytes = ROOM_BYTES,
       .untilNanoseconds = 0}});
  }
  else
  {
    if (!_input.backupAddress || !_input.checkpointAddress)
    {
      return std::unexpected(FixtureFault::NotEncoded);
    }
    const Encoding::NamedNode backup{.keys = SigningGroup(FixtureSecret(_input.seed, SigningPurpose(StandInRole::BackupNode))),
                                     .address = *_input.backupAddress,
                                     .role = Encoding::NodeRole::Backup};
    const Encoding::NamedNode checkpoint{.keys = SigningGroup(FixtureSecret(_input.seed, SigningPurpose(StandInRole::CheckpointNode))),
                                         .address = *_input.checkpointAddress,
                                         .role = Encoding::NodeRole::Checkpoint};
    if (_input.role == StandInRole::Center)
    {
      ask(Encoding::AskNameNode{checkpoint});
      ask(Encoding::AskNameNode{backup});
    }
    else
    {
      // What the person would have written down, worked out here from the fixture's keys.
      const auto sought = [](const Encoding::NamedNode& _node)
      {
        return Encoding::SoughtNode{.address = _node.address,
                                    .number = Encoding::NodeNumberOf(Encoding::NameOf(_node.keys).value_or(Crypto::Hash256{}))};
      };
      ask(Encoding::AskBeginRecovery{
        .identity = Encoding::IdentityNumberOf(_input.identity), .backup = sought(backup), .checkpoint = sought(checkpoint)});
    }
  }
  if (!isWritten)
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  return script;
}

// Version, role, the seed in eight bytes, the number of requests, and each request after its length in four bytes. Every
// number has its least significant byte first.
std::vector<std::uint8_t> WriteStandInScript(const StandInScript& _script) noexcept
{
  std::vector<std::uint8_t> bytes{SCRIPT_VERSION, static_cast<std::uint8_t>(_script.role)};
  for (std::uint32_t shift = 0; shift != 64; shift += 8)
  {
    bytes.push_back(static_cast<std::uint8_t>(_script.seed >> shift));
  }
  bytes.push_back(static_cast<std::uint8_t>(_script.requests.size()));
  for (const std::vector<std::uint8_t>& request : _script.requests)
  {
    for (std::uint32_t shift = 0; shift != 32; shift += 8)
    {
      bytes.push_back(static_cast<std::uint8_t>(request.size() >> shift));
    }
    bytes.insert(bytes.end(), request.begin(), request.end());
  }
  return bytes;
}

std::optional<StandInScript> ReadStandInScript(std::span<const std::uint8_t> _bytes) noexcept
{
  constexpr std::size_t HEADER_BYTES = 11;
  if (_bytes.size() < HEADER_BYTES || _bytes[0] != SCRIPT_VERSION || _bytes[1] < static_cast<std::uint8_t>(StandInRole::BackupNode) ||
      _bytes[1] > static_cast<std::uint8_t>(StandInRole::Recover) || _bytes[10] > STAND_IN_REQUESTS_MAX)
  {
    return std::nullopt;
  }
  StandInScript script{.role = static_cast<StandInRole>(_bytes[1]), .seed = 0, .requests = {}};
  for (std::size_t index = 0; index != 8; ++index)
  {
    script.seed |= static_cast<std::uint64_t>(_bytes[2 + index]) << (8 * index);
  }
  const std::size_t count = _bytes[10];
  std::span<const std::uint8_t> left = _bytes.subspan(HEADER_BYTES);
  for (std::size_t request = 0; request != count; ++request)
  {
    if (left.size() < 4)
    {
      return std::nullopt;
    }
    std::size_t length = 0;
    for (std::size_t index = 0; index != 4; ++index)
    {
      length |= static_cast<std::size_t>(left[index]) << (8 * index);
    }
    left = left.subspan(4);
    if (left.size() < length)
    {
      return std::nullopt;
    }
    script.requests.emplace_back(left.begin(), left.begin() + static_cast<std::ptrdiff_t>(length));
    left = left.subspan(length);
  }
  return left.empty() && !script.requests.empty() ? std::optional(std::move(script)) : std::nullopt;
}

std::expected<void, FixtureFault> LeaveStandInScript(Platform::Port& _port, const StandInScript& _script,
                                                     std::uint64_t _timeoutNanoseconds) noexcept
{
  Encoding::StoreCommit commit;
  if (IsNode(_script.role))
  {
    Encoding::MachineKeys keys;
    keys.signingKeys.emplace_back(ED25519, FixtureSecret(_script.seed, SigningPurpose(_script.role)));
    keys.unwrappingKeys.emplace_back(Crypto::WRAP_ALGORITHM_XWING, FixtureSecret(_script.seed, UnwrappingPurpose(_script.role)));
    // Under a lock, as a broker keeps the keys it draws itself (ADR-144), and the lock is a stand-in's.
    Encoding::RecordKey recordKey;
    std::ranges::copy(FixtureSecret(_script.seed, "stand-in lock record key"), recordKey.Fill().begin());
    Encoding::KeyGroup group;
    {
      const Crypto::SigningKey signing(keys.signingKeys.front().Bytes().first<Crypto::ED25519_SEED_BYTES>());
      const Crypto::PublicKeyView made = signing.PublicKey();
      group.keys.push_back({.algorithm = ED25519, .bytes = {made.bytes.begin(), made.bytes.end()}});
    }
    const auto machine = Encoding::NameOf(group);
    auto value = machine ? Encoding::WriteUnderStandIn(*machine, keys, recordKey, FixtureSecret(_script.seed, "stand-in lock salt"))
                         : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(machine.error()));
    if (!value)
    {
      return std::unexpected(FixtureFault::NotEncoded);
    }
    commit.entries.emplace_back(Encoding::KeptValueEntry{
      .service = Encoding::KeepingService::Broker, .name = Encoding::KEPT_MACHINE_KEYS, .value = std::move(*value)});
  }
  commit.entries.emplace_back(Encoding::KeptValueEntry{
    .service = Encoding::KeepingService::Runtime, .name = KEPT_STAND_IN_SCRIPT, .value = WriteStandInScript(_script)});
  const auto record = Encoding::WriteStoreRecord(commit);
  if (!record)
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  return ReadAndAppend(_port, [](std::span<const std::uint8_t>) {}, *record, _timeoutNanoseconds);
}

std::expected<std::vector<Crypto::Hash256>, FixtureFault> ReadChangeNames(Platform::Port& _port, std::uint64_t _timeoutNanoseconds) noexcept
{
  std::vector<Crypto::Hash256> names;
  const auto read = ReadAndAppend(
    _port,
    [&names](std::span<const std::uint8_t> _bytes)
    {
      const auto record = Encoding::ReadStoreRecord(_bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      for (const Encoding::StoreEntry& entry : commit != nullptr ? commit->entries : std::vector<Encoding::StoreEntry>{})
      {
        if (const auto* held = std::get_if<Encoding::ChangeEntry>(&entry))
        {
          names.push_back(Crypto::HashOf(Crypto::HashKind::Change, held->change));
        }
      }
    },
    {}, _timeoutNanoseconds);
  if (!read)
  {
    return std::unexpected(read.error());
  }
  std::ranges::sort(names);
  names.erase(std::ranges::unique(names).begin(), names.end());
  return names;
}

} // namespace Neuron::FixtureCore
