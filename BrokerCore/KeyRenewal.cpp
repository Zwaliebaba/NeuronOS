// BrokerCore/KeyRenewal.cpp
#include "pch.h"
#include "BrokerCore/KeyRenewal.h"

#include "BrokerCore/StandingKey.h"

#include "Crypto/SigningKey.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Credentials.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/Keys.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Rules/KeyEventLog.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

constexpr std::uint32_t KEYS_ANSWER_BYTES_MAX = static_cast<std::uint32_t>(Encoding::DEVICE_KEYS_BYTES_MAX) + 256;
constexpr std::uint32_t ED25519 = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519);

/// The key a secret makes, or none when it is of an algorithm this build does not sign with.
[[nodiscard]] std::unique_ptr<Crypto::SigningKey> KeyOf(const Encoding::SigningSecret& _secret) noexcept
{
  if (_secret.algorithm != ED25519 || _secret.Bytes().size() != Crypto::ED25519_SEED_BYTES)
  {
    return nullptr;
  }
  return std::make_unique<Crypto::SigningKey>(_secret.Bytes().first<Crypto::ED25519_SEED_BYTES>());
}

/// What is committed: the keys as they are kept from now on, and the certificate of the new working key.
struct Renewal
{
  std::vector<std::uint8_t> keys;
  std::vector<std::uint8_t> credentials;
  /// A standing key under the new working key, for a device that keeps one (ADR-144): the one it has rests on the
  /// old working key, which counts no more, and the broker starts again locked.
  std::optional<std::vector<std::uint8_t>> standing;
};

/// The SignatureRecord of a group of keys over a hash, or nothing where one of them does not sign.
[[nodiscard]] std::vector<std::uint8_t> SignWith(std::span<const Encoding::SigningSecret> _secrets, const Crypto::Hash256& _group,
                                                 const Crypto::Hash256& _subject) noexcept
{
  Encoding::GroupSignature group{.keyGroup = _group, .signatures = {}};
  for (const Encoding::SigningSecret& secret : _secrets)
  {
    const std::unique_ptr<Crypto::SigningKey> key = KeyOf(secret);
    Encoding::Signature signature{.algorithm = secret.algorithm, .bytes = {}};
    if (key == nullptr)
    {
      return {};
    }
    signature.bytes.resize(key->SignatureBytes());
    if (!key->Sign(_subject, signature.bytes))
    {
      return {};
    }
    group.signatures.push_back(std::move(signature));
  }
  return Encoding::WriteSignatureRecord({.subject = _subject, .groups = {std::move(group)}}).value_or(std::vector<std::uint8_t>{});
}

[[nodiscard]] std::optional<Renewal> Make(ServingParts& _parts, Encoding::DeviceKeys&& _keys) noexcept
{
  LocalIdentity& identity = _parts.identity;
  const Crypto::Hash256& self = identity.Self();
  const Encoding::AddDevice* device = identity.log.FindDevice(self);
  const Encoding::WorkingKeyCertificate* old = identity.log.FindCertificate(identity.signer->Name().certificate);
  const auto deviceGroup = device != nullptr ? Encoding::NameOf(device->signingKeys) : std::unexpected(Encoding::EncodingFault::Truncated);
  if (old == nullptr || !deviceGroup || _keys.device != self || _keys.deviceKeys.empty())
  {
    return std::nullopt;
  }

  // One new key for each the working key had, of the same algorithm, from the platform's generator (AGENTS.md R15).
  Encoding::KeyGroup working;
  std::vector<Encoding::SigningSecret> secrets;
  for (const Encoding::SigningSecret& before : _keys.workingKeys)
  {
    std::array<std::uint8_t, Crypto::ED25519_SEED_BYTES> seed{};
    if (before.algorithm != ED25519 || !_parts.port.FillRandom(seed))
    {
      return std::nullopt;
    }
    secrets.emplace_back(ED25519, seed);
    Crypto::SecureWipeObject(seed);
    const std::unique_ptr<Crypto::SigningKey> key = KeyOf(secrets.back());
    const Crypto::PublicKeyView made = key->PublicKey();
    working.keys.push_back({.algorithm = ED25519, .bytes = {made.bytes.begin(), made.bytes.end()}});
  }
  if (working.keys.empty())
  {
    return std::nullopt;
  }

  // It is in force for as long as the one before it was, from now.
  const std::uint64_t now = identity.clock.NowNanoseconds();
  const std::uint64_t lasts = old->expiresAtNanoseconds - std::min(old->issuedAtNanoseconds, old->expiresAtNanoseconds);
  const std::uint64_t expiresAtNanoseconds = lasts > UINT64_MAX - now ? UINT64_MAX : now + lasts;
  auto item = Encoding::WriteWorkingKeyCertificate({.device = self,
                                                    .position = identity.log.LiftsToCite(self),
                                                    .workingKeys = working,
                                                    .issuedAtNanoseconds = now,
                                                    .expiresAtNanoseconds = expiresAtNanoseconds});
  if (!item)
  {
    return std::nullopt;
  }
  Encoding::Credential credential{.kind = Encoding::CredentialKind::WorkingKeyCertificate, .item = std::move(*item), .signatures = {}};
  const Crypto::Hash256 name = Encoding::NameOf(credential);
  credential.signatures = SignWith(_keys.deviceKeys, *deviceGroup, name);
  if (credential.signatures.empty())
  {
    return std::nullopt;
  }

  // A device that a person unlocked keeps a standing key, and the one it has is signed by the working key that ends
  // here. The next is kept with the renewal, so that the device receives when it starts again locked (ADR-144). Where
  // none can be made the renewal goes on without: the device then receives after it was unlocked.
  std::optional<std::vector<std::uint8_t>> standing;
  if (const auto workingGroup = Encoding::NameOf(working); _parts.keepsStandingKey && !identity.isReadOnly && workingGroup)
  {
    standing = MakeStandingKeysUnder(_parts.port, {.name = {.device = self, .certificate = name},
                                                   .workingKeys = working,
                                                   .deviceKeys = device->signingKeys,
                                                   .nowNanoseconds = now,
                                                   .workingExpiresAtNanoseconds = expiresAtNanoseconds,
                                                   .sign = [&secrets, &workingGroup](const Crypto::Hash256& _subject)
                                                   { return SignWith(secrets, *workingGroup, _subject); }});
  }

  _keys.certificate = name;
  _keys.workingKeys = std::move(secrets);
  auto kept = identity.lock.Write(_keys); // under the lock the old ones were under, and its record key (ADR-144)
  auto credentials = Encoding::WriteCredentials({.items = {std::move(credential)}});
  if (!kept || !credentials)
  {
    return std::nullopt;
  }
  return Renewal{.keys = std::move(*kept), .credentials = std::move(*credentials), .standing = std::move(standing)};
}

[[nodiscard]] bool IsDue(const ServingParts& _parts) noexcept
{
  const LocalIdentity& identity = _parts.identity;
  if (identity.signer == nullptr)
  {
    return false; // a locked device has no device key to certify a new one with
  }
  const Crypto::Hash256& self = identity.Self();
  const Rules::DeviceStanding standing = Rules::StandingOf(identity.log.Judged(), self);
  const Encoding::WorkingKeyCertificate* certificate = identity.log.FindCertificate(identity.signer->Name().certificate);
  return standing.isYours && !standing.isRemoved && !standing.isSuspended && certificate != nullptr &&
         !identity.log.IsCertifiedAfterLifts(self, certificate->position);
}

/// Says on the console what the log now makes of this device itself, where that stops it. A console that takes nothing
/// loses the line.
void SayOwnStanding(ServingParts& _parts) noexcept
{
  const LocalIdentity& identity = _parts.identity;
  const Rules::DeviceStanding standing = Rules::StandingOf(identity.log.Judged(), identity.Self());
  if (!standing.isYours)
  {
    // The event that added it is void or left out: a switch of the root keys did not name it, or what it rested on.
    static_cast<void>(_parts.port
                        .WriteLine("This device is no longer a device of yours: the event that added it is void, as after a "
                                   "switch of your root keys. Nothing it signs counts. Add it again with a root key.")
                        .has_value());
    return;
  }
  if (identity.signer == nullptr)
  {
    return; // a locked device has no working key, and signs nothing whatever its algorithm is (ADR-144)
  }
  const Encoding::WorkingKeyCertificate* certificate = identity.log.FindCertificate(identity.signer->Name().certificate);
  if (certificate != nullptr && !identity.log.AreAlgorithmsAccepted(certificate->workingKeys))
  {
    static_cast<void>(_parts.port
                        .WriteLine("This device's working key is of an algorithm your devices no longer accept, and this "
                                   "build has no other. Nothing it signs counts until it is updated.")
                        .has_value());
  }
}

} // namespace

void RenewWorkingKeyIfLifted(ServingParts& _parts) noexcept
{
  SayOwnStanding(_parts);
  if (_parts.isRenewingKey || !IsDue(_parts))
  {
    return;
  }
  _parts.isRenewingKey = true;
  // The device key is kept by the store and held here only while it signs.
  auto record = Encoding::WriteBrokerToStore(Encoding::ReadKeptValue{Encoding::KEPT_DEVICE_KEYS});
  _parts.store.Call(
    std::move(record).value_or(std::vector<std::uint8_t>{}), KEYS_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
    [&_parts](CallResult&& _result)
    {
      const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
      if (bytes == nullptr)
      {
        return; // the store is gone, and the broker with it
      }
      const auto answer = Encoding::ReadBrokerToStoreAnswer(*bytes);
      const auto* read = answer && answer->results ? std::get_if<Encoding::KeptValueRead>(&*answer->results) : nullptr;
      auto keys = read != nullptr && read->bytes
                    ? _parts.identity.lock.ReadDeviceKeys(*read->bytes)
                    : std::expected<Encoding::DeviceKeys, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
      // Another lift may have come in since, and a suspension too: it is judged again as things stand now.
      auto renewal = keys && IsDue(_parts) ? Make(_parts, std::move(*keys)) : std::nullopt;
      if (!renewal)
      {
        _parts.isRenewingKey = false; // tried again when the log changes next
        return;
      }
      _parts.committer.Commit(
        [renewal = std::move(*renewal)](const Encoding::ChainPlace&) mutable -> std::optional<CommitPlan>
        {
          CommitPlan plan;
          plan.entries.emplace_back(Encoding::CommitKeptValue{
            .owner = Encoding::KeptValueOwner::Broker, .value = {.name = Encoding::KEPT_DEVICE_KEYS, .bytes = std::move(renewal.keys)}});
          plan.entries.emplace_back(Encoding::CommitCredentials{std::move(renewal.credentials)});
          if (renewal.standing)
          {
            plan.entries.emplace_back(
              Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                        .value = {.name = Encoding::KEPT_STANDING_KEYS, .bytes = std::move(*renewal.standing)}});
          }
          return plan;
        },
        [&_parts](CommitEnd&& _end)
        {
          _parts.isRenewingKey = false;
          // Kept or not known to be: either way the keys are read again from the store.
          _parts.hasNewKey = _parts.hasNewKey || PCode::EffectOf(_end.outcome) != PCode::Effect::None;
        });
    });
}

} // namespace Neuron::BrokerCore
