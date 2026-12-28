// Tests/ObjectStoreCoreTests/StoreFixtures.h
//
// Records that read and fit together, as a broker and a runtime would hand them to the object store. Nothing in them
// is really signed: the store holds signatures and judges none.
#pragma once

#include "CppUnitTest.h"

#include "Crypto/Hash256.h"
#include "Crypto/HashKind.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Change.h"
#include "Encoding/Chunk.h"
#include "Encoding/Credentials.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/Manifest.h"
#include "Encoding/StoreRecord.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "ObjectStoreCore/CommitJudge.h"
#include "ObjectStoreCore/ItemReading.h"
#include "ObjectStoreCore/StoreIndex.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCoreTests
{

using Bytes = std::vector<std::uint8_t>;
using Crypto::Hash256;

inline constexpr std::uint32_t OBJECT_TYPE = 7;

[[nodiscard]] inline Hash256 Name(std::uint8_t _byte)
{
  Hash256 name{};
  name.fill(_byte);
  return name;
}

[[nodiscard]] inline Bytes TextBytes(std::string_view _text)
{
  return {_text.begin(), _text.end()};
}

/// What a writer wrote, which these tests only give it to write rightly.
[[nodiscard]] inline Bytes Written(std::expected<Bytes, Encoding::EncodingFault> _record)
{
  Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(_record.has_value(), L"a fixture could not be written");
  return std::move(*_record);
}

[[nodiscard]] inline Hash256 ChunkName(const Bytes& _chunk)
{
  return Encoding::NameOfItem(Encoding::ItemKind::Chunk, _chunk);
}

/// The bytes of an item in these records, which the index was handed from the first on, read as the store reads them. None
/// if the index has no such item.
[[nodiscard]] inline std::optional<Bytes> ItemIn(std::span<const Bytes> _records, const ObjectStoreCore::StoreIndex& _index,
                                                 Encoding::ItemKind _kind, const Hash256& _name)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const ObjectStoreCore::HeldItem* item = _index.FindItem(_kind, _name);
  if (item == nullptr)
  {
    return std::nullopt;
  }
  ObjectStoreCore::ItemReading reading;
  const Bytes* bytes = reading.Find(_kind, _name, *item);
  while (const auto record = reading.NextRecord())
  {
    reading.NoteAsked();
    Assert::IsTrue(*record >= 1 && *record <= _records.size(), L"an item is said to be in a record there is none of");
    Assert::IsTrue(reading.Take(*record, _records[static_cast<std::size_t>(*record - 1)]).has_value(), L"an item is not where it is said");
  }
  bytes = reading.Find(_kind, _name, *item);
  Assert::IsTrue(bytes != nullptr && Encoding::NameOfItem(_kind, *bytes) == _name, L"an item reads as another");
  return bytes == nullptr ? std::nullopt : std::optional(*bytes);
}

/// A chunk as the store takes one: the form of ADR-049, with these bytes where the ciphertext is. The store can't tell
/// the difference, and has no key to try.
[[nodiscard]] inline Bytes ChunkOf(std::span<const std::uint8_t> _content)
{
  Encoding::Chunk chunk{.sealed = Bytes(Crypto::CONTENT_TAG_BYTES, 0xC0)};
  chunk.sealed.insert(chunk.sealed.end(), _content.begin(), _content.end());
  return Written(Encoding::WriteChunk(chunk));
}

[[nodiscard]] inline Bytes ChunkOf(std::string_view _text)
{
  const Bytes text = TextBytes(_text);
  return ChunkOf(std::span<const std::uint8_t>(text));
}

/// The record of the one epoch these tests give an object. It has the form of one and wraps nothing. It is the first item
/// of a chain that is this epoch's alone, so that the chains of the devices in a test keep the numbers the test gives them.
struct FixtureEpoch
{
  Bytes record;
  Hash256 name{};
  Encoding::ChainLinkEntry link;
};

[[nodiscard]] inline FixtureEpoch EpochOf(const Hash256& _object)
{
  Hash256 signer = _object;
  signer[0] = static_cast<std::uint8_t>(signer[0] ^ 0xEEU);
  const Encoding::WrappedKey wrap{.keyGroup = {}, .algorithm = 257, .bytes = Bytes(16, 0x54)};
  Encoding::EpochRecord record{.head = {.object = _object,
                                        .signer = {.device = signer, .certificate = Name(0x12)},
                                        .place = {.number = 1, .previous = {}},
                                        .position = {Name(0x61)},
                                        .hostingDecisions = {},
                                        .keyCommitment = Name(0x52)},
                               .recovery = wrap,
                               .readers = {wrap}};
  record.recovery.keyGroup.fill(0x53);
  record.readers.front().keyGroup.fill(0x55);
  FixtureEpoch epoch{.record = Written(Encoding::WriteEpochRecord(record)), .name = {}, .link = {}};
  epoch.name = Encoding::NameOfItem(Encoding::ItemKind::EpochRecord, epoch.record);
  epoch.link = {.device = signer, .link = {.number = 1, .kind = Encoding::LinkKind::EpochRecord, .item = epoch.name, .previous = {}}};
  return epoch;
}

[[nodiscard]] inline Bytes SignaturesOver(const Hash256& _subject, std::uint8_t _keyGroup = 0x31)
{
  return Written(Encoding::WriteSignatureRecord(
    {.subject = _subject, .groups = {{.keyGroup = Name(_keyGroup), .signatures = {{.algorithm = 1, .bytes = Bytes(64, 0x81)}}}}}));
}

/// A grant of an epoch's key to the reader with this key group, as the next item of the chain the epoch's record began.
[[nodiscard]] inline FixtureEpoch GrantOf(const FixtureEpoch& _epoch, const Hash256& _keyGroup)
{
  const Encoding::ChainPlace place{.number = 2, .previous = ObjectStoreCore::LinkOf(_epoch.link.device, _epoch.link.link)};
  FixtureEpoch grant{.record =
                       Written(Encoding::WriteKeyGrant({.head = {.epoch = _epoch.name,
                                                                 .signer = {.device = _epoch.link.device, .certificate = Name(0x12)},
                                                                 .place = place,
                                                                 .position = {Name(0x61)},
                                                                 .hostingDecision = std::nullopt},
                                                        .reader = {.keyGroup = _keyGroup, .algorithm = 257, .bytes = Bytes(16, 0x56)}})),
                     .name = {},
                     .link = {}};
  grant.name = Encoding::NameOfItem(Encoding::ItemKind::KeyGrant, grant.record);
  grant.link = {.device = _epoch.link.device,
                .link = {.number = 2, .kind = Encoding::LinkKind::KeyGrant, .item = grant.name, .previous = place.previous}};
  return grant;
}

/// What the broker commits to start an object's epoch in these tests.
[[nodiscard]] inline std::vector<Encoding::CommitEntry> EpochEntries(const Hash256& _object)
{
  const FixtureEpoch epoch = EpochOf(_object);
  return {Encoding::CommitKeyRecord{.kind = Encoding::KeyRecordKind::Epoch, .record = epoch.record},
          Encoding::CommitSignatures{SignaturesOver(ObjectStoreCore::LinkOf(epoch.link.device, epoch.link.link))}};
}

[[nodiscard]] inline Encoding::KeyGroup SomeKeys(std::uint8_t _byte)
{
  return {.keys = {{.algorithm = 1, .bytes = Bytes(32, _byte)}}};
}

/// The first key event there is.
[[nodiscard]] inline Bytes Inception()
{
  return Written(Encoding::WriteKeyEvent({.restsOn = {},
                                          .hadSeen = {},
                                          .body = Encoding::Inception{.rootKeys = {SomeKeys(0x31)},
                                                                      .fallbackCommitment = Name(0x32),
                                                                      .recoveryKey = SomeKeys(0x33),
                                                                      .algorithms = {.signing = {1}, .wrapping = {257}}}}));
}

/// An event a root key signs, which rests on `_restsOn`.
[[nodiscard]] inline Bytes KeyEventAfter(const std::vector<Hash256>& _restsOn, std::uint64_t _timeNanoseconds)
{
  return Written(Encoding::WriteKeyEvent({.restsOn = _restsOn, .hadSeen = {}, .body = Encoding::LowerTimeFloor{_timeNanoseconds}}));
}

/// The event that adds a device, whose name is the device's. A suspension rests on the one of its signer and the one
/// of the device it suspends.
[[nodiscard]] inline Bytes DeviceAddedAfter(const Hash256& _inception, std::uint8_t _keys)
{
  return Written(Encoding::WriteKeyEvent({.restsOn = {_inception},
                                          .hadSeen = {},
                                          .body = Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                      .nodePlace = {},
                                                                      .isInteractive = true,
                                                                      .signingKeys = SomeKeys(_keys),
                                                                      .unwrappingKeys = SomeKeys(static_cast<std::uint8_t>(_keys + 1))}}));
}

[[nodiscard]] inline Hash256 KeyEventName(const Bytes& _event)
{
  return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event);
}

/// The event that adds a storage node.
[[nodiscard]] inline Bytes StorageNodeAdded()
{
  return Written(Encoding::WriteKeyEvent({.restsOn = {KeyEventName(Inception())},
                                          .hadSeen = {},
                                          .body = Encoding::AddDevice{.role = Encoding::DeviceRole::Node,
                                                                      .nodePlace = Encoding::NodePlace::OnPremises,
                                                                      .isInteractive = false,
                                                                      .signingKeys = SomeKeys(0x50),
                                                                      .unwrappingKeys = SomeKeys(0x51)}}));
}

/// The name of a home device of these tests, one for each number. A store knows it by HomeDevicesAdded.
[[nodiscard]] inline Hash256 HomeDevice(std::uint8_t _number)
{
  return KeyEventName(DeviceAddedAfter(KeyEventName(Inception()), static_cast<std::uint8_t>(0x40 + 2 * _number)));
}

/// A commit of a key event that has no place on a chain.
[[nodiscard]] inline Encoding::StoreCommit KeyEventAlone(const Bytes& _event)
{
  return {.entries = {Encoding::KeyEventEntry{_event}, Encoding::SignatureEntry{SignaturesOver(KeyEventName(_event))}}};
}

/// The commit that adds the first so many home devices.
[[nodiscard]] inline Encoding::StoreCommit HomeDevicesAdded(std::uint8_t _count)
{
  Encoding::StoreCommit commit = KeyEventAlone(Inception());
  for (std::uint8_t number = 0; number != _count; ++number)
  {
    const Encoding::StoreCommit added =
      KeyEventAlone(DeviceAddedAfter(KeyEventName(Inception()), static_cast<std::uint8_t>(0x40 + 2 * number)));
    commit.entries.insert(commit.entries.end(), added.entries.begin(), added.entries.end());
  }
  return commit;
}

[[nodiscard]] inline Encoding::StoreCommit DropOf(std::vector<Hash256> _names)
{
  std::ranges::sort(_names);
  return {.entries = {Encoding::DropKeyEventsEntry{std::move(_names)}}};
}

[[nodiscard]] inline Encoding::Credential SomeCertificate(std::uint8_t _byte)
{
  Encoding::Credential credential{.kind = Encoding::CredentialKind::WorkingKeyCertificate,
                                  .item = Written(Encoding::WriteWorkingKeyCertificate({.device = Name(0x11),
                                                                                        .position = {Name(0x61)},
                                                                                        .workingKeys = SomeKeys(_byte),
                                                                                        .issuedAtNanoseconds = 1'000,
                                                                                        .expiresAtNanoseconds = 2'000})),
                                  .signatures = {}};
  credential.signatures = SignaturesOver(Encoding::NameOf(credential));
  return credential;
}

[[nodiscard]] inline Encoding::ServedIntent Served(std::uint8_t _intent, std::string_view _reply = "reply")
{
  return {.intent = Name(_intent),
          .caller = {.kind = Encoding::PrincipalKind::ActiveObject, .name = Name(0x92)},
          .fingerprint = Name(0x75),
          .endsAtNanoseconds = 5'000,
          .reply = TextBytes(_reply)};
}

/// A change, its manifest if it is a write, and its name, which is an object's too if it creates one. Its signatures
/// are over its link.
struct MadeChange
{
  Hash256 name{};
  Hash256 link{};
  Encoding::CommitChange entry;
};

/// Makes the changes of one device, each the next on its chain.
class DeviceChain
{
public:
  explicit DeviceChain(std::uint8_t _device)
    : m_device(Name(_device))
  {
  }

  explicit DeviceChain(const Hash256& _device)
    : m_device(_device)
  {
  }

  [[nodiscard]] const Hash256& Device() const
  {
    return m_device;
  }

  [[nodiscard]] MadeChange Create(const Encoding::ConsistencyMode& _mode)
  {
    return Next(Encoding::CreateObject{.mode = _mode, .objectType = OBJECT_TYPE, .owningTask = {}, .binding = {}}, {}, {});
  }

  /// An app's value that this device decides, whose every version is the whole of it, so that old ones may go (ADR-130).
  [[nodiscard]] MadeChange CreateValue()
  {
    return Next(
      Encoding::CreateObject{.mode = Encoding::DecidedByOneDevice{m_device},
                             .objectType = Encoding::VALUE_OBJECT_TYPE,
                             .owningTask = {},
                             .binding =
                               Encoding::ActiveBinding{.app = Name(0x6C), .component = Name(0x63), .exportedInterface = Name(0x64)},
                             .isEachVersionWhole = true},
      {}, {});
  }

  [[nodiscard]] MadeChange WriteValue(const Hash256& _object, std::vector<Hash256> _follows, const std::vector<Hash256>& _chunks)
  {
    return Write(_object, std::move(_follows), _chunks, {}, {}, Encoding::VALUE_OBJECT_TYPE);
  }

  /// The chunks are under the object's epoch of these tests, or under the one that is named.
  [[nodiscard]] MadeChange Write(const Hash256& _object, std::vector<Hash256> _follows, const std::vector<Hash256>& _chunks,
                                 std::optional<Hash256> _intent = {}, std::optional<Hash256> _epoch = {},
                                 std::uint32_t _objectType = OBJECT_TYPE)
  {
    const Hash256 epoch = _epoch ? *_epoch : EpochOf(_object).name;
    Encoding::Manifest manifest{
      .object = _object, .device = m_device, .number = m_last.number + 1, .objectType = _objectType, .contentVersion = 1, .chunks = {}};
    for (const Hash256& chunk : _chunks)
    {
      manifest.chunks.push_back({.address = chunk, .epoch = epoch, .writer = m_device});
    }
    Bytes bytes = Written(Encoding::WriteManifest(manifest));
    const Hash256 name = Encoding::NameOfItem(Encoding::ItemKind::Manifest, bytes);
    std::ranges::sort(_follows);
    return Next(Encoding::WriteObject{.object = _object, .follows = std::move(_follows), .manifest = name}, std::move(bytes), _intent);
  }

  /// A link whose item the store does not hold. What the item is has to be said, since it is in the link.
  [[nodiscard]] Encoding::CommitLink Link(std::uint8_t _item, Encoding::LinkKind _kind)
  {
    const Encoding::ChainEntry entry{.number = m_last.number + 1, .kind = _kind, .item = Name(_item), .previous = m_last.hash};
    m_last = {.number = entry.number, .hash = ObjectStoreCore::LinkOf(m_device, entry)};
    return {.device = m_device, .entry = entry};
  }

  /// Where the next stands, and to stand there again.
  [[nodiscard]] Encoding::ItemLink Last() const
  {
    return m_last;
  }
  void GoBackTo(const Encoding::ItemLink& _last)
  {
    m_last = _last;
  }

private:
  [[nodiscard]] MadeChange Next(std::variant<Encoding::CreateObject, Encoding::WriteObject> _body, Bytes _manifest,
                                std::optional<Hash256> _intent)
  {
    const Encoding::ChainPlace place{.number = m_last.number + 1, .previous = m_last.hash};
    Bytes change = Written(Encoding::WriteChange({.signer = {.device = m_device, .certificate = Name(0x12)},
                                                  .place = place,
                                                  .position = {Name(0x61)},
                                                  .delegation = {},
                                                  .intent = _intent,
                                                  .body = std::move(_body)}));
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, change);
    m_last = {.number = place.number, .hash = Encoding::LinkOf(m_device, place, Encoding::LinkKind::Change, name)};
    return {
      .name = name, .link = m_last.hash, .entry = {.change = std::move(change), .manifest = std::move(_manifest), .inheritedHead = {}}};
  }

  Hash256 m_device;
  Encoding::ItemLink m_last;
};

} // namespace Neuron::ObjectStoreCoreTests
