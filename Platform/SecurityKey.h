// Platform/SecurityKey.h
//
// What a process asks a security key through its port, and what comes back (ADR-145, ADR-146). The port carries both and
// judges only what no other code can see: which way the answer came, and whether each part is of a size that a security
// key's can have. What the key said is unread.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace Neuron::Platform
{

/// The credentials a question names, and the longest ID of one.
inline constexpr std::size_t SECURITY_KEY_CREDENTIAL_COUNT_MAX = 8;
inline constexpr std::size_t SECURITY_KEY_ID_BYTES_MAX = 255;
/// The longest name and title, which are printable ASCII, and the most client data.
inline constexpr std::size_t SECURITY_KEY_TEXT_BYTES_MAX = 64;
inline constexpr std::size_t SECURITY_KEY_CLIENT_DATA_BYTES_MAX = 1024;
/// What a key says at most. An answer with more is refused.
inline constexpr std::size_t SECURITY_KEY_DATA_BYTES_MAX = 1024;
inline constexpr std::size_t SECURITY_KEY_SIGNATURE_BYTES_MAX = 72;
/// The bytes of an owner, of a salt and of a secret, each exactly.
inline constexpr std::size_t SECURITY_KEY_NUMBER_BYTES = 32;

enum class SecurityKeyTask : std::uint8_t
{
  /// Makes a credential that can sign with ECDSA on P-256, for `number` as its owner. It is discoverable, or it can give
  /// secrets. A key that holds one of the credentials named makes none. The PIN is always asked for.
  MakeCredential = 1,
  /// Signs with one of the credentials named, or, if none is named and the PIN is required, with a discoverable one of the
  /// name's that the person chooses.
  Sign = 2,
  /// Signs, and gives the secret of one of the credentials named for `number` as the salt, which reaches the key as it is
  /// here. The PIN is always asked for.
  GiveSecret = 3
};

/// R8: a public aggregate, so plain fields. Every view must outlive the call it is passed to, and no longer.
struct SecurityKeyQuestion
{
  SecurityKeyTask task = SecurityKeyTask::Sign;
  std::string_view name;  // WebAuthn's RP ID
  std::string_view title; // for the person, where the platform shows what a new credential is for
  std::span<const std::uint8_t> clientData;
  std::span<const std::span<const std::uint8_t>> credentials;
  std::span<const std::uint8_t> number; // SECURITY_KEY_NUMBER_BYTES, or none to sign
  bool isPinRequired = true;            // false only to sign, with a credential that is named
  /// Of a new credential: the key itself keeps it, so that it signs without being named. Then the key wants the PIN, and
  /// one that can't promise that makes none.
  bool isDiscoverable = false;
};

/// Whether this is one a port may ask: every size within its bound, and nothing given that the task has no use for.
[[nodiscard]] bool IsSecurityKeyQuestion(const SecurityKeyQuestion& _question) noexcept;

enum class SecurityKeyOutcome : std::uint8_t
{
  /// A security key answered.
  Answered = 1,
  /// The person or GiveUpSecurityKey ended it, or nobody came in time.
  GivenUp = 2,
  /// The key holds a credential that was named, so it made none.
  AlreadyHeld = 3,
  /// Something answered that isn't on USB or NFC, or the platform didn't say what it was.
  NotASecurityKey = 4,
  /// The platform's functions are too old for this, or not there.
  PlatformTooOld = 5,
  /// The platform or the key refused, or what came isn't what a security key says.
  Refused = 6,
  /// The key has no room for another discoverable credential.
  KeyFull = 7
};

/// The way an answer came to the platform.
enum class SecurityKeyWay : std::uint8_t
{
  Unsaid, // the platform doesn't say, or says several
  Usb,
  Nfc,
  Other // a phone, the machine's own, or a program that a person installed
};

/// What a platform gave a port as the answer to a question, before the port has judged it.
/// R8: a public aggregate, so plain fields.
struct SecurityKeySaid
{
  SecurityKeyWay way = SecurityKeyWay::Unsaid;
  bool canGiveSecrets = false; // of a new credential, as is the next
  bool isDiscoverable = false;
  std::span<const std::uint8_t> credential{};
  std::span<const std::uint8_t> authenticatorData{};
  std::span<const std::uint8_t> signature{};
  std::span<const std::uint8_t> secret{};
};

/// Whether a security key itself answered the task, with all that it takes and nothing more, each within its size:
/// Answered, NotASecurityKey or Refused. `_isDiscoverable` is the question's.
[[nodiscard]] SecurityKeyOutcome JudgeSecurityKey(SecurityKeyTask _task, bool _isDiscoverable, const SecurityKeySaid& _said) noexcept;

} // namespace Neuron::Platform
