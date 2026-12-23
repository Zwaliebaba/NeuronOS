// ObjectStoreCore/SyncAnswers.h
//
// What the object store answers another device's store (ADR-062). Every request asks what is held here and changes
// nothing, so an answer is a function of the index and the request. Like every answer of the store, it is given only
// once all it was made from is durable (ADR-055).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/ChainShape.h"
#include "ObjectStoreCore/ItemReading.h"
#include "ObjectStoreCore/StoreIndex.h"
#include "Sync/SyncMessage.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How much of manifests one answer is looked up in (AGENTS.md R16). There is always at least one of them, and an asker
/// asks again for what an answer left out.
inline constexpr std::uint64_t ANSWER_MANIFEST_BYTES_MAX = std::uint64_t{16} << 20u;

/// Where each key event and each credential stands in its list, and the two digests, kept up as the lists grow. A list
/// only grows, until key events are dropped: then theirs is gone through again.
class RecordPlaces
{
public:
  /// Takes in what the lists have gained.
  void CatchUp(const StoreIndex& _index) noexcept;

  [[nodiscard]] const std::size_t* FindKeyEvent(const Crypto::Hash256& _name) const noexcept;
  [[nodiscard]] const std::size_t* FindCredential(const Crypto::Hash256& _name) const noexcept;
  [[nodiscard]] const Sync::RecordDigest& KeyEventDigest() const noexcept;
  [[nodiscard]] const Sync::RecordDigest& CredentialDigest() const noexcept;

private:
  std::map<Crypto::Hash256, std::size_t> m_keyEvents;
  std::map<Crypto::Hash256, std::size_t> m_credentials;
  std::uint64_t m_keyEventDropCount = 0;
  std::size_t m_keyEventCount = 0;
  std::size_t m_credentialCount = 0;
  Sync::RecordDigest m_keyEventDigest;
  Sync::RecordDigest m_credentialDigest;
};

/// What an item that a change leads to is stored as.
[[nodiscard]] Encoding::ItemKind ItemKindOf(Sync::NeededKind _kind) noexcept;

/// An answer, and the objects it carries something of: the identity broker's egress check goes by those
/// (Encoding/BrokerStoreCalls.h).
struct SyncServed
{
  std::vector<Crypto::Hash256> objects;   // changes or items, in ascending order
  std::vector<Crypto::Hash256> described; // the creation and nothing else, in ascending order
  Sync::SyncAnswer answer;
};

/// `_places` has caught up with the index. `_shared` is what this device and the asking one share: a change of
/// anything else is given as a link, and nothing it leads to is given at all (ADR-118).
/// While `_reading` lacks something, this is no answer (ObjectStoreCore/StoreAnswers.h).
[[nodiscard]] SyncServed AnswerSync(const StoreIndex& _index, const RecordPlaces& _places, const Sync::SyncRequest& _request,
                                    const SharedObjects& _shared, ItemReading& _reading) noexcept;

} // namespace Neuron::ObjectStoreCore
