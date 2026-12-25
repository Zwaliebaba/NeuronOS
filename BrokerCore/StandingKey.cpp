// BrokerCore/StandingKey.cpp
#include "pch.h"
#include "BrokerCore/StandingKey.h"

#include "BrokerCore/SessionProofs.h"
#include "Crypto/HashKind.h"
#include "Crypto/SecureWipe.h"
#include "Crypto/SigningKey.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/Keys.h"
#include "Encoding/StandingCertificate.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

constexpr std::uint32_t ED25519 = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519);

} // namespace

std::optional<std::vector<std::uint8_t>> MakeStandingKeys(Platform::Port& _port, const LocalIdentity& _identity) noexcept
{
  const Crypto::Hash256& self = _identity.Self();
  const Encoding::SigningDevice& signer = _identity.signer->Name();
  const Encoding::AddDevice* device = _identity.log.FindDevice(self);
  const Encoding::WorkingKeyCertificate* working = _identity.log.FindCertificate(signer.certificate);
  const Rules::DeviceStanding standing = Rules::StandingOf(_identity.log.Judged(), self);
  // Nobody takes a locked session from a device that is removed or suspended, or under a working key from before a
  // lift. Such a device gets its key when it is unlocked after that has changed.
  // Nor does a device that came back from a backup and only reads sign anything (ADR-083).
  if (_identity.isReadOnly || device == nullptr || working == nullptr || !standing.isYours || standing.isRemoved || standing.isSuspended ||
      !_identity.log.IsCertifiedAfterLifts(self, working->position))
  {
    return std::nullopt;
  }
  return MakeStandingKeysUnder(_port, {.name = signer,
                                       .workingKeys = working->workingKeys,
                                       .deviceKeys = device->signingKeys,
                                       .nowNanoseconds = _identity.clock.NowNanoseconds(),
                                       .workingExpiresAtNanoseconds = working->expiresAtNanoseconds,
                                       .sign = [&_identity](const Crypto::Hash256& _subject) { return _identity.signer->Sign(_subject); }});
}

std::optional<std::vector<std::uint8_t>> MakeStandingKeysUnder(Platform::Port& _port, const StandingSigner& _signer) noexcept
{
  const std::uint64_t now = _signer.nowNanoseconds;
  if (now >= _signer.workingExpiresAtNanoseconds)
  {
    return std::nullopt;
  }
  const std::uint64_t expiresAtNanoseconds =
    std::min(now + std::min(STANDING_CERTIFICATE_NANOSECONDS, UINT64_MAX - now), _signer.workingExpiresAtNanoseconds);

  // One new key for each the working key has, of the same algorithm, from the platform's generator (AGENTS.md R15).
  Encoding::StandingKeys kept;
  Encoding::KeyGroup group;
  for (const Encoding::PublicKey& before : _signer.workingKeys.keys)
  {
    std::array<std::uint8_t, Crypto::ED25519_SEED_BYTES> seed{};
    if (before.algorithm != ED25519 || !_port.FillRandom(seed))
    {
      return std::nullopt;
    }
    kept.secrets.emplace_back(ED25519, seed);
    const Crypto::SigningKey key(seed);
    Crypto::SecureWipeObject(seed);
    const Crypto::PublicKeyView made = key.PublicKey();
    group.keys.push_back({.algorithm = ED25519, .bytes = {made.bytes.begin(), made.bytes.end()}});
  }
  // A standing key that is one of the device's other keys would let a locked device's proof stand for more than a
  // locked device. A generator that gives the same bytes twice is broken, and nothing is made with it.
  if (group.keys.empty() || group == _signer.workingKeys || group == _signer.deviceKeys)
  {
    return std::nullopt;
  }

  auto item = Encoding::WriteStandingCertificate(
    {.signer = _signer.name, .standingKeys = std::move(group), .issuedAtNanoseconds = now, .expiresAtNanoseconds = expiresAtNanoseconds});
  if (!item)
  {
    return std::nullopt;
  }
  kept.signatures = _signer.sign(Crypto::HashOf(Crypto::HashKind::StandingCertificate, *item));
  kept.certificate = std::move(*item);
  if (kept.signatures.empty())
  {
    return std::nullopt;
  }
  auto written = Encoding::WriteStandingKeys(kept);
  return written ? std::optional(std::move(*written)) : std::nullopt;
}

bool KeepNewStandingKey(ServingParts& _parts) noexcept
{
  auto keys = MakeStandingKeys(_parts.port, _parts.identity);
  if (!keys)
  {
    return false;
  }
  _parts.committer.Commit(
    [keys = std::move(*keys)](const Encoding::ChainPlace&) mutable -> std::optional<CommitPlan>
    {
      CommitPlan plan;
      plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                          .value = {.name = Encoding::KEPT_STANDING_KEYS, .bytes = std::move(keys)}});
      return plan;
    },
    [](CommitEnd&&) {});
  return true;
}

} // namespace Neuron::BrokerCore
