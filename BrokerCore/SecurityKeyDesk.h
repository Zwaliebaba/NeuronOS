// BrokerCore/SecurityKeyDesk.h
//
// The root keys that are security keys: the person's desk for making one and for signing with one (ADR-146). It is asked
// what is wanted, asks the security key itself, and says how it goes whenever it is asked that (Encoding/RootKeyDesk.h).
//
// NOTHING THAT ARRIVES HERE IS BELIEVED. A runtime that was taken over can have Windows's window shown, as often as the
// launcher lets it, and no more than that: a root key signs only a record that this broker prepared for it, and a new root
// key counts for nothing before an event that a standing one signed.
//
// Which credentials belong to which root key is kept as the broker's kept value 17, for this device alone: it is written
// before anybody is told of a new root key, because two of the three can't be found again without their IDs. For the same
// reason a book that this broker can't read, or of which the store said nothing, is never written over: until the broker
// starts again it keeps nothing and makes no root key, and every root key still signs, after its PIN.
//
// Nothing signs the ID that comes with an answer. One that was learned so is forgotten when an ask that names it fails.
//
// No real security key has been near this.
#pragma once

#include "BrokerCore/OwnerDoor.h"
#include "BrokerCore/RootKeyMaker.h"
#include "BrokerCore/SecurityKeyAsker.h"
#include "Crypto/Hash256.h"
#include "Encoding/Keys.h"
#include "Encoding/RootKeyDesk.h"
#include "Platform/Port.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// How many root keys that were made here and are in no log so far are remembered. An older one can't be used any more.
inline constexpr std::size_t UNUSED_ROOT_KEYS_MAX = 4;

class SecurityKeyDesk
{
public:
  using OnAnswer = OwnerDoor::OnAnswer;

  /// A root key of the judged log, or one that the storage nodes named.
  struct RootKey
  {
    Encoding::KeyGroup keys;
    bool isStanding = true;

    bool operator==(const RootKey&) const = default;
  };

  struct Host
  {
    /// Every one that was ever named. Those that are no security keys are passed over here.
    std::function<std::vector<RootKey>()> rootKeys;
    /// Whether any list of algorithms that the log holds has what security keys sign with. Where none has, a root key on one
    /// would sign key events and then no approval and no permit for a backup, and no switch could change that. Asked where
    /// one can be made. Whether the log accepts it now is judged where the event that adds the key is prepared: a list
    /// that a forger stated doesn't keep the person from making the key that the switch away from it names.
    std::function<bool()> couldSecurityKeysBeAccepted;
    /// Whether this broker prepared that record, the last, for the root key of that name.
    std::function<bool(Encoding::RootKeySigns, const Crypto::Hash256&, std::span<const std::uint8_t>)> isPrepared;
    /// Reads the kept book, and writes it and says whether it is kept. A machine without an identity has neither: it keeps
    /// nothing and makes no root key. What reads is told whether the store said anything, and then the book or that there
    /// is none.
    std::function<void(std::function<void(bool, std::optional<std::vector<std::uint8_t>>&&)>&&)> read;
    std::function<void(std::vector<std::uint8_t>&&, std::function<void(bool)>&&)> keep;
  };

  /// The port and the asker outlive the desk, and so does everything the host's functions reach. What they are given is
  /// called while the desk is there or not at all.
  SecurityKeyDesk(Platform::Port& _port, SecurityKeyAsker& _asker, Host&& _host) noexcept;
  ~SecurityKeyDesk();
  SecurityKeyDesk(const SecurityKeyDesk&) = delete;
  SecurityKeyDesk& operator=(const SecurityKeyDesk&) = delete;
  SecurityKeyDesk(SecurityKeyDesk&&) = delete;
  SecurityKeyDesk& operator=(SecurityKeyDesk&&) = delete;

  /// Reads the book. Until it is read, whatever takes a security key is answered Busy.
  void Start() noexcept;
  /// Answered before this returns.
  void Serve(std::span<const std::uint8_t> _body, const OnAnswer& _onAnswer) noexcept;

  /// Whether this broker made that root key and used it with the PIN, and no log named it so far. An event that adds any
  /// other is not prepared here: the person couldn't tell by what a page shows whose key it is.
  [[nodiscard]] bool IsMadeHere(const Encoding::KeyGroup& _rootKey) const noexcept;
  /// Whether this broker made that root key, by its book alone. A switch may name one that an event which it leaves out
  /// has named.
  [[nodiscard]] bool HasMade(const Encoding::KeyGroup& _rootKey) const noexcept;

private:
  using Progress = Encoding::RootKeyProgress;

  [[nodiscard]] std::vector<RootKey> SecurityKeys() const noexcept;
  void Begin(std::uint64_t _number) noexcept;
  void EndWhatIsUnderWay(bool _mayKeep = true) noexcept;
  void Make(const Encoding::AskMakeRootKey& _asked) noexcept;
  void Sign(const Encoding::AskSignWithRootKey& _asked) noexcept;
  void OnStep(const RootKeyStep& _step) noexcept;
  void OnMade(RootKeyMaker::Result&& _result) noexcept;
  /// `_asked` are the root keys that could answer, in the order of the question's credentials.
  void OnSigned(const std::vector<Encoding::KeyGroup>& _asked, const Crypto::Hash256& _subject, bool _hasNoId,
                SecurityKeyResult&& _result) noexcept;
  void Fail(Encoding::RootKeyTrouble _trouble, bool _isOtherUnknown = false, bool _mayLeaveEntry = false) noexcept;
  [[nodiscard]] Progress ProgressOf(std::uint64_t _number) const noexcept;

  [[nodiscard]] const Encoding::KeptRootKey* FindKept(const Encoding::KeyGroup& _rootKey) const noexcept;
  void Learn(const Encoding::KeyGroup& _rootKey, const std::vector<std::uint8_t>& _id) noexcept;
  /// Forgets an ID that was learned from an answer, which nothing proved. One of a key that was made here stays.
  void ForgetLearned(const Encoding::KeyGroup& _rootKey) noexcept;
  /// Adds or replaces an entry, and leaves out what there is no room for.
  void PutKept(Encoding::KeptRootKey&& _rootKey) noexcept;
  void KeepBook(std::function<void(bool)>&& _onKept) noexcept;

  SecurityKeyAsker& m_asker;
  Host m_host;
  RootKeyMaker m_maker;
  Encoding::RootKeyBook m_book;
  bool m_isRead = false;
  bool m_isBookOurs = false;          // there was none, or one that reads: only then is it written
  std::optional<Progress> m_progress; // of the last that was begun and not given up
  bool m_isSigning = false;
  std::optional<Encoding::KeyGroup> m_namedInAsk; // the root key whose ID the ask that is out names
  /// Root keys whose learned ID an ask has named since the broker started, and the key signed. Only then is the ID known.
  std::vector<Encoding::KeyGroup> m_proven;
  std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};

} // namespace Neuron::BrokerCore
