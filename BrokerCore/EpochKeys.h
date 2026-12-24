// BrokerCore/EpochKeys.h
//
// The keys of the epochs of your objects (Design/Objects.md, "Encryption and keys"; ADR-049, ADR-072). The broker is
// the one process that holds this device's unwrapping key, so it is the one that gets an epoch's key out of its record,
// starts a new epoch when the rules say that the last one may not be written under any more, and wraps a key again for
// a device that became a reader later.
//
// The runtime is handed a key and never a wrap. What it is handed stays in this device's memory and goes to no store.
//
// THE FORMATS AND THE CODE HAVE HAD NO INDEPENDENT REVIEW. Until they have, this protects no real secret (ADR-072).
#pragma once

#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Encoding/EpochKey.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/Manifest.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Ipc/CallEvent.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::BrokerCore
{

/// The epochs whose keys are held open at once (AGENTS.md R16). Beyond it all are forgotten, and read again when asked.
inline constexpr std::size_t KNOWN_EPOCHS_MAX = 1024;
/// How many of an object's epochs are tried before a new one is started: those that came last.
inline constexpr std::size_t EPOCH_CANDIDATES_MAX = 8;
/// How long another device is waited for when the runtime gave no time.
inline constexpr std::uint64_t KEY_ASK_NANOSECONDS = 30'000'000'000ULL;

class EpochKeys
{
public:
  using OnAnswer = std::function<void(Encoding::PeerKeyAnswer&&)>;
  /// An epoch and its key, which are good for as long as the call lasts, or two nulls.
  using OnWritable = std::function<void(const Crypto::Hash256*, const Encoding::EpochKey*)>;

  /// The parts outlive this.
  explicit EpochKeys(ServingParts& _parts) noexcept;

  /// Without an epoch: one to write under, started now if there is none. With one: its key, to read with.
  void Serve(Ipc::IncomingCallId _call, const Encoding::FindEpoch& _question, std::uint64_t _deadlineNanoseconds) noexcept;
  void Serve(Ipc::IncomingCallId _call, const Encoding::FindKeepingKey& _question) noexcept;

  /// An epoch to write under for the broker itself, which seals what its audit log holds (ADR-091).
  void FindWritableKey(const Crypto::Hash256& _object, std::uint64_t _deadlineNanoseconds, OnWritable&& _onWritable) noexcept;

  /// Another device asks for the key of an epoch, wrapped for itself.
  void Receive(const Crypto::Hash256& _from, const Encoding::PeerKeyAsk& _asked, OnAnswer&& _onAnswer) noexcept;

  /// Whether this device may sign a version with these chunks now: each is its own, under an epoch of the object that it
  /// was handed here and may still write under. So nothing is written under an epoch that a removed device reads, however
  /// long ago the runtime asked.
  [[nodiscard]] bool MayWriteUnder(const Crypto::Hash256& _object, std::span<const Encoding::ManifestChunk> _chunks) const noexcept;

  /// The key of an epoch that is being started: from what the port's generator gave, this device's hedging key, the
  /// record's head with ones where the key's commitment goes (WrapContextOf), and who reads, in ascending order.
  /// Public for the tests, which can't make a generator repeat itself at will.
  static void DeriveEpochKey(std::span<const std::uint8_t, Crypto::CONTENT_KEY_BYTES> _fresh,
                             const Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES>& _hedgingKey, const Crypto::Hash256& _draft,
                             const Crypto::Hash256& _recoveryGroup, std::span<const Crypto::Hash256> _readerGroups,
                             Encoding::EpochKey& _outKey) noexcept;

private:
  struct Known
  {
    Crypto::Hash256 object{};
    Encoding::EpochRecord record;
    std::vector<Crypto::Hash256> readers; // the devices its key is wrapped for
    bool areReadersKnown = false;         // each wrap is for a device the log names
    Encoding::EpochKey key;
  };
  struct Failure
  {
    PCode::Outcome outcome = PCode::Outcome::Rejected;
    std::uint32_t detail = 0;
  };
  /// The epoch whose key is now known, or why it is not.
  using OnOpened = std::function<void(const Crypto::Hash256*, const Known*, Failure)>;
  struct Opening
  {
    Crypto::Hash256 object{};
    Crypto::Hash256 epoch{};
    bool mayAskPeers = false;
    std::uint64_t deadlineNanoseconds = 0;
    OnOpened onOpened;
    Encoding::EpochRecord record;
    std::vector<Crypto::Hash256> peers; // still to ask
  };
  struct Writing
  {
    OnOpened onFound;
    Crypto::Hash256 object{};
    std::uint64_t deadlineNanoseconds = 0;
    std::vector<Crypto::Hash256> candidates;
    std::size_t next = 0;
    // Of the epoch that is being started.
    Crypto::Hash256 started{};
    std::optional<Known> made;
  };
  struct Granting
  {
    Crypto::Hash256 to{};
    Crypto::Hash256 epoch{};
    Crypto::Hash256 object{};
    OnAnswer onAnswer;
    std::vector<std::uint8_t> grant;
  };
  struct Host
  {
    Crypto::Hash256 device{};
    Crypto::Hash256 decision{};
  };

  template <class Result, class Request, class Fn> void AskStore(const Request& _request, Fn&& _goOn) noexcept;

  void Open(const std::shared_ptr<Opening>& _opening) noexcept;
  void Take(const std::shared_ptr<Opening>& _opening, const Encoding::EpochRead& _read) noexcept;
  void AskNextPeer(const std::shared_ptr<Opening>& _opening) noexcept;
  void GrantToSelf(const Crypto::Hash256& _object, const Crypto::Hash256& _epoch) noexcept;
  void TakeGrant(const std::shared_ptr<Opening>& _opening, std::vector<std::uint8_t>&& _grant) noexcept;
  const Known* Keep(const Crypto::Hash256& _epoch, Known&& _known) noexcept;
  [[nodiscard]] std::optional<Encoding::EpochKey> OpenGrant(const Encoding::EpochRecord& _record, const Crypto::Hash256& _epoch,
                                                            std::span<const std::uint8_t> _grant) const noexcept;

  void FindWritable(const std::shared_ptr<Writing>& _writing) noexcept;
  void TryCandidate(const std::shared_ptr<Writing>& _writing) noexcept;
  void Start(const std::shared_ptr<Writing>& _writing) noexcept;
  [[nodiscard]] std::optional<CommitPlan> BuildEpoch(Writing& _writing, const Encoding::ChainPlace& _place) noexcept;
  [[nodiscard]] std::optional<CommitPlan> BuildGrant(Granting& _granting, const Encoding::ChainPlace& _place) noexcept;

  /// The devices that host an object now, each with the decision that lasts longest. False when a creation is missing.
  [[nodiscard]] bool FindHosts(const Crypto::Hash256& _object, std::vector<Host>& _outHosts) const noexcept;
  [[nodiscard]] bool IsWritable(const Crypto::Hash256& _epoch, const Known& _known) const noexcept;
  /// Fills what a wrap is made with: from the port's generator, and bound to the key and to whom it is wrapped for, so
  /// that a generator that repeats itself never gives one wrap's randomness to another.
  [[nodiscard]] bool FillWrapRandom(const Crypto::Hash256& _context, const Crypto::Hash256& _reader, const Encoding::EpochKey& _key,
                                    std::span<std::uint8_t, Crypto::XWING_RANDOM_BYTES> _outRandom) noexcept;
  [[nodiscard]] std::optional<Encoding::WrappedKey> Wrap(const Crypto::Hash256& _context, const Encoding::KeyGroup& _reader,
                                                         const Encoding::EpochKey& _key) noexcept;

  void SayFound(Ipc::IncomingCallId _call, const Crypto::Hash256& _epoch, const Known& _known) noexcept;
  void Say(Ipc::IncomingCallId _call, Failure _failure) noexcept;

  ServingParts& m_parts;
  std::map<Crypto::Hash256, Known> m_known;                         // by the epoch's name
  std::map<Crypto::Hash256, Crypto::Hash256> m_writing;             // the epoch each object was last written under here
  std::set<std::pair<Crypto::Hash256, Crypto::Hash256>> m_granting; // an epoch and a device: a grant is being committed
  std::set<Crypto::Hash256> m_ungranted; // epochs of m_known that the recovery key opened and this device has no grant for
};

} // namespace Neuron::BrokerCore
