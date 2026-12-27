// Tools/FixtureCore/OwnerBox.cpp
#include "pch.h"
#include "Tools/FixtureCore/OwnerBox.h"
#include "Crypto/HashBasedSigningKey.h"
#include "Crypto/HashKind.h"
#include "Crypto/SigningKey.h"
#include "Encoding/Keys.h"
#include "Encoding/StoreRecord.h"
#include "Platform/Event.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace Neuron::FixtureCore
{

namespace
{

constexpr std::uint32_t ED25519 = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519);

/// Takes from a record of the store what it says of the two boxes. The last one read stands.
void Look(std::span<const std::uint8_t> _record, OwnerBoxes& _boxes) noexcept
{
  const auto record = Encoding::ReadStoreRecord(_record);
  const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
  if (commit == nullptr)
  {
    return;
  }
  for (const Encoding::StoreEntry& entry : commit->entries)
  {
    const auto* kept = std::get_if<Encoding::KeptValueEntry>(&entry);
    if (kept == nullptr || kept->service != Encoding::KeepingService::Broker || !kept->value)
    {
      continue;
    }
    if (kept->name == Encoding::KEPT_OWNER_OUTBOX)
    {
      if (auto outbox = Encoding::ReadOwnerOutbox(*kept->value))
      {
        _boxes.lastNumber = std::max(_boxes.lastNumber, outbox->doneThrough);
        _boxes.outbox = std::move(*outbox);
      }
    }
    else if (kept->name == Encoding::KEPT_OWNER_INBOX)
    {
      const auto inbox = Encoding::ReadOwnerInbox(*kept->value);
      if (inbox && !inbox->requests.empty())
      {
        _boxes.lastNumber = std::max(_boxes.lastNumber, inbox->requests.back().number);
      }
    }
  }
}

[[nodiscard]] std::string_view PurposeOf(FixtureRootKey _key) noexcept
{
  switch (_key)
  {
  case FixtureRootKey::One:
    return "root key one";
  case FixtureRootKey::Two:
    return "root key two";
  case FixtureRootKey::Three:
    return "root key three";
  case FixtureRootKey::Four:
    break;
  }
  return "root key four";
}

[[nodiscard]] Encoding::KeyGroup GroupOf(const Crypto::SigningKey& _key) noexcept
{
  const Crypto::PublicKeyView view = _key.PublicKey();
  Encoding::KeyGroup group;
  group.keys.push_back({.algorithm = ED25519, .bytes = {view.bytes.begin(), view.bytes.end()}});
  return group;
}

/// One group's signature over a subject, by a software key.
[[nodiscard]] std::optional<Encoding::GroupSignature> SignatureOf(const Crypto::SigningKey& _key, const Crypto::Hash256& _subject) noexcept
{
  const auto name = Encoding::NameOf(GroupOf(_key));
  std::vector<std::uint8_t> signature(_key.SignatureBytes());
  if (!name || !_key.Sign(_subject, signature))
  {
    return std::nullopt;
  }
  return Encoding::GroupSignature{.keyGroup = *name, .signatures = {{.algorithm = ED25519, .bytes = std::move(signature)}}};
}

/// A record of the signatures of several groups over one subject, in the order of the groups' names.
[[nodiscard]] std::expected<std::vector<std::uint8_t>, FixtureFault> Together(const Crypto::Hash256& _subject,
                                                                              std::vector<Encoding::GroupSignature> _groups) noexcept
{
  std::ranges::sort(_groups, {}, &Encoding::GroupSignature::keyGroup);
  auto record = Encoding::WriteSignatureRecord({.subject = _subject, .groups = std::move(_groups)});
  if (!record)
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  return std::move(*record);
}

} // namespace

std::expected<OwnerBoxes, FixtureFault> ExchangeOwnerBoxes(Platform::Port& _port, std::span<const std::vector<std::uint8_t>> _requests,
                                                           std::uint64_t _timeoutNanoseconds) noexcept
{
  if (_requests.size() > Encoding::OWNER_INBOX_REQUESTS_MAX)
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  const auto store = _port.OpenStore(Encoding::OBJECT_STORE_NAME);
  if (!store)
  {
    return std::unexpected(FixtureFault::StoreNotWritten);
  }
  const auto fail = [&](FixtureFault _fault) noexcept
  {
    _port.CloseStore(*store);
    return std::unexpected(_fault);
  };

  OwnerBoxes boxes;
  std::vector<std::uint8_t> record;
  std::uint64_t durableAt = 0;
  bool isAppended = false;
  while (true)
  {
    const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + _timeoutNanoseconds);
    if (const auto* read = std::get_if<Platform::RecordRead>(&event))
    {
      Look(read->bytes, boxes);
    }
    else if (const auto* opened = std::get_if<Platform::StoreOpened>(&event))
    {
      if (_requests.empty())
      {
        _port.CloseStore(*store);
        return boxes;
      }
      Encoding::OwnerInbox inbox;
      boxes.firstNumber = boxes.lastNumber + 1;
      for (const std::vector<std::uint8_t>& request : _requests)
      {
        inbox.requests.push_back({.number = ++boxes.lastNumber, .record = request});
      }
      const auto value = Encoding::WriteOwnerInbox(inbox);
      auto written = value ? Encoding::WriteStoreRecord(Encoding::StoreCommit{
                               .entries = {Encoding::KeptValueEntry{
                                 .service = Encoding::KeepingService::Broker, .name = Encoding::KEPT_OWNER_INBOX, .value = *value}}})
                           : std::unexpected(value.error());
      if (!written)
      {
        return fail(FixtureFault::NotEncoded);
      }
      record = std::move(*written);
      durableAt = opened->recordCount + 1;
      isAppended = _port.Append(*store, record).has_value();
      if (!isAppended || !_port.Flush(*store).has_value())
      {
        return fail(FixtureFault::StoreNotWritten);
      }
    }
    else if (const auto* durable = std::get_if<Platform::StoreDurable>(&event))
    {
      if (isAppended && durable->recordCount >= durableAt)
      {
        _port.CloseStore(*store);
        return boxes;
      }
    }
    else if (std::holds_alternative<Platform::StoreFailed>(event))
    {
      return std::unexpected(FixtureFault::StoreNotWritten); // a store that failed is closed already
    }
    else if (std::holds_alternative<Platform::TimedOut>(event) || std::holds_alternative<Platform::StopAsked>(event))
    {
      return fail(FixtureFault::StoreNotWritten);
    }
  }
}

std::expected<Crypto::Hash256, FixtureFault> RootKeyName(FixtureSeed _seed, FixtureRootKey _key) noexcept
{
  const Crypto::SigningKey key(FixtureSecret(_seed, PurposeOf(_key)));
  const auto name = Encoding::NameOf(GroupOf(key));
  if (!name)
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  return *name;
}

FixtureRootKeys::FixtureRootKeys(FixtureSeed _seed) noexcept
  : m_seed(_seed)
{
}

std::vector<Crypto::Hash256> FixtureRootKeys::Keys() const noexcept
{
  std::vector<Crypto::Hash256> names;
  names.reserve(3);
  for (const FixtureRootKey key : {FixtureRootKey::One, FixtureRootKey::Two, FixtureRootKey::Three})
  {
    if (const auto name = RootKeyName(m_seed, key); name && (key != FixtureRootKey::Three || m_isThirdMade))
    {
      names.push_back(*name);
    }
  }
  return names;
}

bool FixtureRootKeys::IsStandIn() const noexcept
{
  return true;
}

std::optional<FixtureRootKey> FixtureRootKeys::Find(const Crypto::Hash256& _rootKey) const noexcept
{
  for (const FixtureRootKey key : {FixtureRootKey::One, FixtureRootKey::Two, FixtureRootKey::Three})
  {
    if (RootKeyName(m_seed, key) == _rootKey && (key != FixtureRootKey::Three || m_isThirdMade))
    {
      return key;
    }
  }
  return std::nullopt;
}

void FixtureRootKeys::Make(bool /*isUnsureAllowed*/, OnMade _onProgress) noexcept
{
  if (std::exchange(m_isThirdMade, true))
  {
    _onProgress({.stage = Views::RootKeyStage::AlreadyYours}, nullptr);
    return;
  }
  const Encoding::KeyGroup group = GroupOf(Crypto::SigningKey(FixtureSecret(m_seed, PurposeOf(FixtureRootKey::Three))));
  _onProgress({.stage = Views::RootKeyStage::Done}, &group);
}

void FixtureRootKeys::Sign(const Crypto::Hash256& _rootKey, RuntimeServiceCore::SignedKind _kind, std::span<const std::uint8_t> _record,
                           OnSigned _onProgress) noexcept
{
  const auto key = Find(_rootKey);
  const auto kind = _kind == RuntimeServiceCore::SignedKind::KeyEvent   ? Crypto::HashKind::KeyEvent
                    : _kind == RuntimeServiceCore::SignedKind::Approval ? Crypto::HashKind::Approval
                                                                        : Crypto::HashKind::BackupPermit;
  const auto signatures = key ? SignNameWithRootKey(m_seed, *key, Crypto::HashOf(kind, _record))
                              : std::expected<std::vector<std::uint8_t>, FixtureFault>(std::unexpected(FixtureFault::NotEncoded));
  _onProgress({.stage = signatures ? Views::RootKeyStage::Done : Views::RootKeyStage::NotUsable}, signatures ? &*signatures : nullptr);
}

void FixtureRootKeys::GoOn() noexcept {}

void FixtureRootKeys::GiveUp() noexcept {}

std::optional<RuntimeServiceCore::LockSecret> FixtureRootKeys::SecretOfLock(const Crypto::Hash256& _rootKey,
                                                                            const Crypto::Hash256& _salt) noexcept
{
  const auto key = Find(_rootKey);
  if (!key)
  {
    return std::nullopt;
  }
  const Crypto::Hash256 secret = FixtureSecret(m_seed, *key == FixtureRootKey::One   ? LOCK_SECRET_OF_ROOT_KEY_ONE
                                                       : *key == FixtureRootKey::Two ? LOCK_SECRET_OF_ROOT_KEY_TWO
                                                                                     : LOCK_SECRET_OF_ROOT_KEY_THREE);
  return RuntimeServiceCore::LockSecret{.salt = _salt, .kind = Encoding::LockSecretKind::StandIn, .secret = {secret.begin(), secret.end()}};
}

std::optional<RuntimeServiceCore::LockSecret> FixtureRootKeys::SecretForNewLock(const Crypto::Hash256& _rootKey) noexcept
{
  return SecretOfLock(_rootKey, FixtureSecret(m_seed, "recovery key lock salt, made at a screen " + std::to_string(++m_madeCount)));
}

std::expected<std::vector<std::uint8_t>, FixtureFault> SignNameWithRootKey(FixtureSeed _seed, FixtureRootKey _key,
                                                                           const Crypto::Hash256& _name) noexcept
{
  const Crypto::SigningKey key(FixtureSecret(_seed, PurposeOf(_key)));
  const auto group = Encoding::NameOf(GroupOf(key));
  std::vector<std::uint8_t> signature(key.SignatureBytes());
  if (!group || !key.Sign(_name, signature))
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  Encoding::SignatureRecord record{.subject = _name, .groups = {}};
  record.groups.push_back({.keyGroup = *group, .signatures = {{.algorithm = ED25519, .bytes = std::move(signature)}}});
  auto signatures = Encoding::WriteSignatureRecord(record);
  if (!signatures)
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  return std::move(*signatures);
}

std::expected<Encoding::SignedRecord, FixtureFault> SignWithRootKey(FixtureSeed _seed, FixtureRootKey _key,
                                                                    std::span<const std::uint8_t> _event) noexcept
{
  auto signatures = SignNameWithRootKey(_seed, _key, Crypto::HashOf(Crypto::HashKind::KeyEvent, _event));
  if (!signatures)
  {
    return std::unexpected(signatures.error());
  }
  return Encoding::SignedRecord{.record = {_event.begin(), _event.end()}, .signatures = std::move(*signatures)};
}

Encoding::KeyGroup FallbackKeyGroup() noexcept
{
  Encoding::KeyGroup group;
  group.keys.push_back({.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SlhDsaSha2Small128),
                        .bytes = {FIXTURE_FALLBACK_PUBLIC_KEY.begin(), FIXTURE_FALLBACK_PUBLIC_KEY.end()}});
  return group;
}

FixtureFallbackKeys::FixtureFallbackKeys(FixtureSeed _seed) noexcept
  : m_seed(_seed)
{
}

bool FixtureFallbackKeys::IsStandIn() const noexcept
{
  return true;
}

void FixtureFallbackKeys::Open(std::span<const Crypto::Hash256> /*_commitments*/, OnOpened _onOpened) noexcept
{
  const Encoding::KeyGroup group = FallbackKeyGroup();
  _onOpened(&group);
}

void FixtureFallbackKeys::MakeNext(OnNext _onNext) noexcept
{
  const Crypto::Hash256 commitment = FixtureSecret(m_seed, "next fallback key, which nobody has");
  _onNext(&commitment);
}

void FixtureFallbackKeys::Sign(const Crypto::Hash256& _name, OnSigned _onSigned) noexcept
{
  static_assert(FIXTURE_FALLBACK_SECRET_BYTES == Crypto::HASH_BASED_SECRET_BYTES);
  const Crypto::HashBasedSigningKey fallback(FIXTURE_FALLBACK_SECRET);
  const auto fallbackName = Encoding::NameOf(FallbackKeyGroup());
  std::vector<std::uint8_t> signature(fallback.SignatureBytes());
  if (!fallbackName || !fallback.Sign(_name, signature))
  {
    _onSigned(nullptr);
    return;
  }
  const auto record =
    Together(_name, {{.keyGroup = *fallbackName,
                      .signatures = {{.algorithm = static_cast<std::uint32_t>(fallback.Algorithm()), .bytes = std::move(signature)}}}});
  _onSigned(record ? &*record : nullptr);
}

void FixtureFallbackKeys::GiveUp() noexcept {}

std::expected<Encoding::SwitchWish, FixtureFault> SwitchWishFor(FixtureSeed _seed, std::vector<Crypto::Hash256> _notYours) noexcept
{
  const Crypto::SigningKey three(FixtureSecret(_seed, PurposeOf(FixtureRootKey::Three)));
  const Crypto::SigningKey four(FixtureSecret(_seed, PurposeOf(FixtureRootKey::Four)));
  Encoding::SwitchWish wish{.fallbackKey = FallbackKeyGroup(),
                            .rootKeys = {GroupOf(three), GroupOf(four)},
                            .nextFallbackCommitment = FixtureSecret(_seed, "next fallback key, which nobody has"),
                            .notYours = std::move(_notYours)};
  const auto first = Encoding::NameOf(wish.rootKeys[0]);
  const auto second = Encoding::NameOf(wish.rootKeys[1]);
  if (!first || !second)
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  if (*second < *first)
  {
    std::swap(wish.rootKeys[0], wish.rootKeys[1]);
  }
  std::ranges::sort(wish.notYours);
  return wish;
}

std::expected<Encoding::AskSubmitSwitch, FixtureFault> SignSwitch(FixtureSeed _seed, FixtureRootKey _key,
                                                                  std::span<const std::uint8_t> _event) noexcept
{
  static_assert(FIXTURE_FALLBACK_SECRET_BYTES == Crypto::HASH_BASED_SECRET_BYTES);
  const Crypto::Hash256 subject = Crypto::HashOf(Crypto::HashKind::KeyEvent, _event);
  const Crypto::HashBasedSigningKey fallback(FIXTURE_FALLBACK_SECRET);
  const auto fallbackName = Encoding::NameOf(FallbackKeyGroup());
  std::vector<std::uint8_t> fallbackSignature(fallback.SignatureBytes());
  const auto root = SignatureOf(Crypto::SigningKey(FixtureSecret(_seed, PurposeOf(_key))), subject);
  const auto three = SignatureOf(Crypto::SigningKey(FixtureSecret(_seed, PurposeOf(FixtureRootKey::Three))), subject);
  const auto four = SignatureOf(Crypto::SigningKey(FixtureSecret(_seed, PurposeOf(FixtureRootKey::Four))), subject);
  if (!fallbackName || !root || !three || !four || !fallback.Sign(subject, fallbackSignature))
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  auto signatures = Together(
    subject, {*root,
              {.keyGroup = *fallbackName,
               .signatures = {{.algorithm = static_cast<std::uint32_t>(fallback.Algorithm()), .bytes = std::move(fallbackSignature)}}}});
  auto shown = Together(subject, {*three, *four});
  if (!signatures || !shown)
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  return Encoding::AskSubmitSwitch{.event = {.record = {_event.begin(), _event.end()}, .signatures = std::move(*signatures)},
                                   .shown = std::move(*shown)};
}

} // namespace Neuron::FixtureCore
