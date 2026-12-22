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
#include "Encoding/Credentials.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/Manifest.h"
#include "Encoding/StoreRecord.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "ObjectStoreCore/CommitJudge.h"
#include "ObjectStoreCore/StoreIndex.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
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

[[nodiscard]] inline Bytes SignaturesOver(const Hash256& _subject, std::uint8_t _keyGroup = 0x31)
{
  return Written(Encoding::WriteSignatureRecord(
    {.subject = _subject, .groups = {{.keyGroup = Name(_keyGroup), .signatures = {{.algorithm = 1, .bytes = Bytes(64, 0x81)}}}}}));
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

/// A commit of a key event that has no place on a chain.
[[nodiscard]] inline Encoding::StoreCommit KeyEventAlone(const Bytes& _event)
{
  return {.entries = {Encoding::KeyEventEntry{_event}, Encoding::SignatureEntry{SignaturesOver(KeyEventName(_event))}}};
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

  [[nodiscard]] MadeChange Write(const Hash256& _object, std::vector<Hash256> _follows, const std::vector<Hash256>& _chunks,
                                 std::optional<Hash256> _intent = {})
  {
    Encoding::Manifest manifest{
      .object = _object, .device = m_device, .number = m_last.number + 1, .objectType = OBJECT_TYPE, .contentVersion = 1, .chunks = {}};
    for (const Hash256& chunk : _chunks)
    {
      manifest.chunks.push_back({.address = chunk, .epoch = Name(0x51), .writer = m_device});
    }
    Bytes bytes = Written(Encoding::WriteManifest(manifest));
    const Hash256 name = Encoding::NameOfItem(Encoding::ItemKind::Manifest, bytes);
    std::ranges::sort(_follows);
    return Next(Encoding::WriteObject{.object = _object, .follows = std::move(_follows), .manifest = name}, std::move(bytes), _intent);
  }

  /// A link whose item the store does not hold.
  [[nodiscard]] Encoding::CommitLink Link(std::uint8_t _item)
  {
    const Encoding::ChainEntry entry{.number = m_last.number + 1, .item = Name(_item), .previous = m_last.hash};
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
    m_last = {.number = place.number, .hash = Encoding::LinkOf(m_device, place, name)};
    return {.name = name, .link = m_last.hash, .entry = {.change = std::move(change), .manifest = std::move(_manifest)}};
  }

  Hash256 m_device;
  Encoding::ItemLink m_last;
};

} // namespace Neuron::ObjectStoreCoreTests
