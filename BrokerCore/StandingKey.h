// BrokerCore/StandingKey.h
//
// The standing key of a device that has a lock (ADR-144, "What a locked device is to the others"). Each time a person
// unlocks the device, its broker draws a new one, has the working key sign a certificate for it, and has the store
// keep both in the clear. A locked broker proves its sessions with it: it has no other key then. The key signs the
// certificates of such sessions and nothing else, and it is worth those until its certificate ends.
#pragma once

#include "BrokerCore/LocalIdentity.h"
#include "BrokerCore/ServingParts.h"
#include "BrokerCore/SessionProofs.h"
#include "Platform/Port.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

/// A new standing key with its certificate, as the store keeps it (Encoding::StandingKeys). The certificate ends
/// after 30 days, or with the working key's own certificate where that is sooner: it is worth nothing after that
/// anyway, and a thief is told nothing longer than it holds. None where the device has no working key that counts
/// now, where a key could not be drawn, or where nothing could be signed.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> MakeStandingKeys(Platform::Port& _port, const LocalIdentity& _identity) noexcept;

/// The working key a standing key rests on, where it is not the one the identity signs with now: the one a renewal
/// is about to keep (BrokerCore/KeyRenewal.h). `sign` gives the SignatureRecord of that working key over a hash.
struct StandingSigner
{
  Encoding::SigningDevice name; // the device, and the certificate of that working key
  const Encoding::KeyGroup& workingKeys;
  const Encoding::KeyGroup& deviceKeys;
  std::uint64_t nowNanoseconds = 0;
  std::uint64_t workingExpiresAtNanoseconds = 0;
  std::function<std::vector<std::uint8_t>(const Crypto::Hash256&)> sign;
};

/// The same under a working key that is named so. It judges nothing: whoever calls it knows that the key counts.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> MakeStandingKeysUnder(Platform::Port& _port, const StandingSigner& _signer) noexcept;

/// How long an unlocked device keeps one standing key before it makes the next: half of what the key counts for, so
/// that a device which is locked at any moment still receives for as long again.
inline constexpr std::uint64_t STANDING_KEY_RENEWAL_NANOSECONDS = STANDING_CERTIFICATE_NANOSECONDS / 2;
/// How soon it tries again where none could be made: the device is suspended, or only reads, or has no key that counts.
inline constexpr std::uint64_t STANDING_KEY_RETRY_NANOSECONDS = 600 * NANOSECONDS_PER_SECOND;

/// Makes one and has the store keep it, in the place of the one before. False where none was made. Nobody waits for
/// the keeping: a device whose standing key was not kept receives nothing while it is locked.
[[nodiscard]] bool KeepNewStandingKey(ServingParts& _parts) noexcept;

} // namespace Neuron::BrokerCore
