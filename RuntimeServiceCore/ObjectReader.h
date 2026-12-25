// RuntimeServiceCore/ObjectReader.h
//
// The objects the workspace is made of, as this device holds them (ADR-107): how each was created, which of its changes
// count, and for a merge object the document they make together. It also writes new versions of merge objects.
//
// The store may have been taken over, so what it hands out is checked against the name it was asked for, and the broker
// says which changes count. A change that does not count adds nothing, whoever is shown as its signer.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Change.h"
#include "Encoding/Manifest.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "RuntimeServiceCore/CallBook.h"
#include "RuntimeServiceCore/ContentSeal.h"
#include "WorkspaceCore/MergeDocument.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

enum class ReadContent : std::uint8_t
{
  No, // how it was made and which changes count, and nothing of what is in it
  Yes // of a merge object
};

/// What is known of an object that was opened.
/// R8: a public aggregate, so plain fields.
struct ReadObjectState
{
  std::optional<Encoding::CreateObject> creation; // nothing where the object is not on this device
  Crypto::Hash256 createdBy{};
  Encoding::ChangeVerdict creationVerdict = Encoding::ChangeVerdict::NotYet;
  std::uint64_t heldCount = 0;       // changes held for review
  std::uint64_t unreadableCount = 0; // changes that count and that this device can't open
  std::uint64_t missingCount = 0;    // changes that count and whose content is not on this device
  bool isRead = false;               // to the end of what the store held, at least once
};

class ObjectReader
{
public:
  /// `_onChange` hears of each object of which something new is known.
  ObjectReader(CallBook& _calls, std::function<void(const Crypto::Hash256&)> _onChange) noexcept;

  /// Reads an object from now on, unless it is read already.
  void Open(const Crypto::Hash256& _object, ReadContent _content) noexcept;
  /// Drops every object that is not among these and that nothing is being written to.
  void KeepOnly(const std::set<Crypto::Hash256>& _objects) noexcept;

  [[nodiscard]] bool IsOpen(const Crypto::Hash256& _object) const noexcept;
  [[nodiscard]] const ReadObjectState* StateOf(const Crypto::Hash256& _object) const noexcept;
  /// The document of a merge object that was read at least once.
  [[nodiscard]] const WorkspaceCore::MergeDocument* DocumentOf(const Crypto::Hash256& _object) const noexcept;

  /// The store said that the object has more changes.
  void OnObjectChanged(const Crypto::Hash256& _object) noexcept;
  /// The broker sees your identity another way, so any verdict may be another.
  void OnViewChanged() noexcept;
  /// The broker can open more than before, as after the recovery key was opened: what had no key is asked for again now.
  /// That happens by itself too, less and less often, since a change can come before its key.
  void OnKeysFound() noexcept;
  /// Another device may give a key, so it is asked again soon, at the times of TaskPinning.
  void OnDeviceHeard() noexcept;

  /// Makes the edit over what is known then, and says what became of it. Done also where it changed nothing.
  using OnWritten = std::function<void(PCode::Outcome, std::uint32_t)>;
  void Write(const Crypto::Hash256& _object, WorkspaceCore::Edit _edit, OnWritten _onWritten) noexcept;

  /// Tries again what failed.
  void OnTime() noexcept;
  [[nodiscard]] std::uint64_t NextDeadlineNanoseconds() const noexcept;

private:
  struct HeldChange
  {
    Crypto::Hash256 name{};
    std::vector<std::uint8_t> bytes;
    std::vector<Crypto::Hash256> follows;
    std::vector<Encoding::ManifestChunk> chunks;
    std::vector<std::uint8_t> content;
    std::size_t readChunks = 0;
    Encoding::ChangeVerdict verdict = Encoding::ChangeVerdict::NotYet;
    bool isUnreadable = false;
    bool hasNoKey = false;  // it is that because this device had no key of its epoch
    bool isMissing = false; // until something else is heard of the object
  };
  struct PendingWrite
  {
    WorkspaceCore::Edit edit;
    OnWritten onWritten;
    bool hasSealedAgain = false;
  };
  struct Entry
  {
    ReadContent content = ReadContent::No;
    ReadObjectState state;
    std::vector<std::uint8_t> creationBytes;
    std::vector<HeldChange> changes; // in the store's order, which never changes
    std::optional<WorkspaceCore::MergeDocument> document;
    std::size_t judged = 0; // of `changes`
    bool isCreationJudged = false;
    bool isAtEnd = false;
    bool isBusy = false;
    bool isNew = false; // something changed that the document doesn't have yet
    std::uint64_t retryAtNanoseconds = 0;
    std::uint64_t keysAtNanoseconds = 0;      // when what had no key is asked for again
    std::uint64_t keysWaitedNanoseconds = 0;  // before the last time
    std::vector<Crypto::Hash256> epochsToAsk; // again, one after the other; the first is being asked for
    std::deque<PendingWrite> writes;
  };

  void Pump(const Crypto::Hash256& _object) noexcept;
  void Fail(const Crypto::Hash256& _object) noexcept;
  /// Nobody gave the key of this epoch now, so what waits for it isn't read either.
  void GiveUpEpoch(Entry& _entry, const Crypto::Hash256& _epoch) noexcept;
  /// Asks again for the epochs that had no key, beside whatever else is done for the object: a key that never comes holds
  /// up neither what can be read nor what is written.
  void AskForEpochs(const Crypto::Hash256& _object) noexcept;
  void WaitForKeys(Entry& _entry) noexcept;
  /// True where something had no key.
  static bool AskAgainForKeys(Entry& _entry) noexcept;
  void ReadCreation(const Crypto::Hash256& _object) noexcept;
  void Judge(const Crypto::Hash256& _object, Entry& _entry) noexcept;
  void ReadMore(const Crypto::Hash256& _object, Entry& _entry) noexcept;
  void ReadChunk(const Crypto::Hash256& _object, Entry& _entry, std::size_t _change) noexcept;
  void Build(const Crypto::Hash256& _object, Entry& _entry) noexcept;
  void StartWrite(const Crypto::Hash256& _object, Entry& _entry) noexcept;
  void Seal(const Crypto::Hash256& _object, WorkspaceCore::WrittenEdit _written) noexcept;
  void EndWrite(const Crypto::Hash256& _object, PCode::Outcome _outcome, std::uint32_t _detail) noexcept;
  [[nodiscard]] Entry* Find(const Crypto::Hash256& _object) noexcept;

  CallBook& m_calls;
  std::function<void(const Crypto::Hash256&)> m_onChange;
  std::map<Crypto::Hash256, Entry> m_entries;
  EpochKeys m_keys;
};

} // namespace Neuron::RuntimeServiceCore
