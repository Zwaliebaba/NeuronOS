// Encoding/RootKeyDesk.h
//
// What the person asks of their root keys on security keys, and what the broker answers (ADR-146). It is the body of an
// owner's request for the root keys' desk (Encoding/OwnerRequest.h), and like every such request it gives no authority by
// itself: what a root key signs is judged where it is handed in. The broker asks a root key to sign only what it prepared
// itself, and the person sees what that is on the page that asks for it.
//
// A person has to find a key and touch it. So making and signing are begun with one request, and how it goes is asked with
// another, as often as whoever shows it likes. One is under way at a time.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t ROOT_KEY_REQUEST_VERSION = 1;
inline constexpr std::uint16_t ROOT_KEY_RESULT_VERSION = 1;
inline constexpr std::size_t ROOT_KEY_REQUEST_BYTES_MAX = KEY_EVENT_BYTES_MAX + 256;
inline constexpr std::size_t ROOT_KEY_RESULT_BYTES_MAX = std::size_t{16} * 1024;

/// What a root key signs. It is signed under the name that its kind gives it (Crypto/HashKind.h).
enum class RootKeySigns : std::uint8_t
{
  KeyEvent = 1,
  Approval = 2,
  BackupPermit = 3 // that a machine without an identity may read a storage node (Encoding/BackupMessages.h)
};

/// Makes a root key on a security key that holds none of yours. `number` is drawn by whoever asks, and is never zero: the
/// same number again changes nothing and says how that one stands, and another ends what is under way and begins anew.
struct AskMakeRootKey
{
  std::uint64_t number = 0;
  /// The person was told that nobody can tell whether the key is a root key of theirs already, and goes on.
  bool isUnsureAllowed = false;

  bool operator==(const AskMakeRootKey&) const = default;
};

struct AskSignWithRootKey
{
  std::uint64_t number = 0;
  Crypto::Hash256 rootKey{}; // NameOf the root key
  RootKeySigns kind = RootKeySigns::KeyEvent;
  std::vector<std::uint8_t> record; // whole, as the broker prepared it

  bool operator==(const AskSignWithRootKey&) const = default;
};

/// The person swapped the keys, after SwapKeys.
struct AskGoOnWithRootKey
{
  std::uint64_t number = 0;

  bool operator==(const AskGoOnWithRootKey&) const = default;
};

/// Ends it, and forgets how it ended.
struct AskGiveUpRootKey
{
  std::uint64_t number = 0;

  bool operator==(const AskGiveUpRootKey&) const = default;
};

struct AskRootKeyProgress
{
  std::uint64_t number = 0;

  bool operator==(const AskRootKeyProgress&) const = default;
};

/// Which root keys the broker can ask, at the desk of a device or of a machine that comes back.
struct AskRootKeysHere
{
  bool operator==(const AskRootKeysHere&) const = default;
};

/// A request's kind is its place in this list, counted from 1.
using RootKeyRequest =
  std::variant<AskMakeRootKey, AskSignWithRootKey, AskGoOnWithRootKey, AskGiveUpRootKey, AskRootKeyProgress, AskRootKeysHere>;

enum class RootKeyStage : std::uint8_t
{
  Nothing = 1, // nothing goes by that number: it never began, was given up, or the broker started again
  Touch,       // the key in `rootKey` is to be put in and touched, or the new one where none is named
  SwapKeys,    // that key is to be taken out and the new one put in, and then AskGoOnWithRootKey
  Done,
  Failed // `trouble` says why, and the same may be asked again under a new number
};

enum class RootKeyTrouble : std::uint8_t
{
  NotAnswered = 1, // nobody touched a key in time, or the person closed Windows's window
  AlreadyYours,    // the key that is in is one of your root keys already
  NotUsable,       // a phone, a Windows Hello credential, or a key that can't give secrets
  WindowsTooOld,
  Refused,     // the security key or Windows said no
  NotRight,    // what came back isn't an answer to what was asked
  NoScreen,    // nobody is signed in, or the screen is locked
  TooSoon,     // keys were asked too often. After a while it can be asked again
  NotAsked,    // this machine couldn't ask
  KeyFull,     // the security key has no room for another credential
  NotPrepared, // the record isn't one that this broker prepared for that root key: nothing was asked
  NotKept,     // the store didn't keep which credentials the new key has, so it can't be used, or can't, and nothing was asked
  NotAccepted, // this identity's log doesn't accept what security keys sign with, so nothing was asked
  OtherKey     // the security key that answered is none of those that were asked
};

/// How one of them stands.
struct RootKeyProgress
{
  std::uint64_t number = 0;
  RootKeyStage stage = RootKeyStage::Nothing;
  std::optional<Crypto::Hash256> rootKey{}; // with Touch alone
  std::uint32_t step = 0;                   // of `stepCount`, from 1, with Touch and SwapKeys. A new key takes several touches
  std::uint32_t stepCount = 0;
  std::optional<RootKeyTrouble> trouble{}; // with Failed, and then only
  /// One of your root keys whose credential this device doesn't know wasn't there to say which it is. So nobody can tell
  /// whether a new key is that same one.
  bool isOtherUnknown = false;
  /// A credential may have been left on the security key, or would be by giving up now. The person may delete an entry of
  /// today. With Failed and Touch alone.
  bool mayLeaveEntry = false;
  std::optional<KeyGroup> made{};         // with Done after AskMakeRootKey: the new root key, which nothing of yours knows yet
  std::vector<std::uint8_t> signatures{}; // with Done after AskSignWithRootKey: a SignatureRecord. Empty otherwise

  bool operator==(const RootKeyProgress&) const = default;
};

struct RootKeysHere
{
  std::vector<Crypto::Hash256> rootKeys; // by the names of their groups, in ascending order

  bool operator==(const RootKeysHere&) const = default;
};

inline constexpr std::size_t ROOT_KEYS_HERE_MAX = 16; // a machine that comes back has those that two nodes named

using RootKeyResult = std::variant<RootKeyProgress, RootKeysHere>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRootKeyRequest(const RootKeyRequest& _request) noexcept;
[[nodiscard]] std::expected<RootKeyRequest, EncodingFault> ReadRootKeyRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRootKeyResult(const RootKeyResult& _result) noexcept;
[[nodiscard]] std::expected<RootKeyResult, EncodingFault> ReadRootKeyResult(std::span<const std::uint8_t> _bytes) noexcept;

// ── Which credentials are whose ──
//
// The key log has the public half of the credential that a root key signs with, and nothing else of a security key. What a
// device learned beside that, it keeps for itself. None of it is secret. Without it a root key still signs, after its PIN.

inline constexpr Crypto::Hash256 KEPT_ROOT_KEY_BOOK{17};
inline constexpr std::uint16_t ROOT_KEY_BOOK_VERSION = 1;
inline constexpr std::size_t ROOT_KEY_BOOK_KEYS_MAX = 32;
inline constexpr std::size_t ROOT_KEY_BOOK_BYTES_MAX = std::size_t{64} * 1024;

struct KeptCredential
{
  std::vector<std::uint8_t> id;        // 1 to CREDENTIAL_ID_BYTES_MAX bytes
  std::vector<std::uint8_t> publicKey; // SECURITY_KEY_PUBLIC_KEY_BYTES

  bool operator==(const KeptCredential&) const = default;
};

struct KeptRootKey
{
  KeptCredential signing; // its public half names the root key
  // What it gives secrets with. A root key that was made here has both.
  std::optional<KeptCredential> recovery{};
  std::optional<KeptCredential> unlocking{};

  bool operator==(const KeptRootKey&) const = default;
};

struct RootKeyBook
{
  std::vector<KeptRootKey> keys; // the oldest first

  bool operator==(const RootKeyBook&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRootKeyBook(const RootKeyBook& _book) noexcept;
[[nodiscard]] std::expected<RootKeyBook, EncodingFault> ReadRootKeyBook(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
