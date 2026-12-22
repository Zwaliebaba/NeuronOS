// Tools/FixtureCore/FixtureState.cpp
//
// Every write below goes through a Builder that keeps the first fault: once one record could not be written, the
// later ones are not tried, and the fault is what BuildFixture answers.
#include "pch.h"
#include "Tools/FixtureCore/FixtureState.h"
#include "Crypto/HashKind.h"
#include "Crypto/SigningKey.h"
#include "Encoding/Change.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/SigningChain.h"
#include "Encoding/StartedPrograms.h"
#include "Encoding/Token.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Tools/FixtureCore/ComponentInterface.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace Neuron::FixtureCore
{

namespace
{

using Records = std::vector<std::vector<std::uint8_t>>;

constexpr std::uint64_t NANOSECONDS_PER_SECOND = 1'000'000'000;
constexpr std::uint32_t ED25519 = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519);
constexpr std::size_t STUB_KEY_BYTES = 32;

/// One Ed25519 key, with the group of one it is and the secret it is made from.
struct SignerKey
{
  explicit SignerKey(const Crypto::Hash256& _secret) noexcept
    : secret(_secret),
      key(secret)
  {
    const Crypto::PublicKeyView view = key.PublicKey();
    group.keys.push_back({.algorithm = ED25519, .bytes = {view.bytes.begin(), view.bytes.end()}});
  }

  Crypto::Hash256 secret;
  Crypto::SigningKey key;
  Encoding::KeyGroup group;
};

class Builder
{
public:
  [[nodiscard]] bool HasFailed() const noexcept
  {
    return m_hasFailed;
  }

  /// The bytes of a record that was written, or none and the fault kept.
  [[nodiscard]] std::vector<std::uint8_t> Take(std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> _written) noexcept
  {
    if (!_written)
    {
      m_hasFailed = true;
      return {};
    }
    return std::move(*_written);
  }

  [[nodiscard]] Crypto::Hash256 GroupName(const Encoding::KeyGroup& _group) noexcept
  {
    const auto name = Encoding::NameOf(_group);
    if (!name)
    {
      m_hasFailed = true;
      return {};
    }
    return *name;
  }

  /// The signature record of `_signer` over `_subject`.
  [[nodiscard]] std::vector<std::uint8_t> Sign(const SignerKey& _signer, const Crypto::Hash256& _subject) noexcept
  {
    std::vector<std::uint8_t> signature(_signer.key.SignatureBytes());
    if (!_signer.key.Sign(_subject, signature))
    {
      m_hasFailed = true;
      return {};
    }
    Encoding::SignatureRecord record{.subject = _subject, .groups = {}};
    record.groups.push_back({.keyGroup = GroupName(_signer.group), .signatures = {{.algorithm = ED25519, .bytes = std::move(signature)}}});
    return Take(Encoding::WriteSignatureRecord(record));
  }

  /// One commit, appended to each of the stores given.
  void Commit(std::initializer_list<Records*> _stores, std::vector<Encoding::StoreEntry> _entries) noexcept
  {
    const std::vector<std::uint8_t> record = Take(Encoding::WriteStoreRecord(Encoding::StoreCommit{.entries = std::move(_entries)}));
    for (Records* store : _stores)
    {
      store->push_back(record);
    }
  }

  void Item(std::initializer_list<Records*> _stores, std::span<const std::uint8_t> _component) noexcept
  {
    const auto records = Encoding::WriteItem(Encoding::ItemKind::Component, _component);
    if (!records)
    {
      m_hasFailed = true;
      return;
    }
    for (Records* store : _stores)
    {
      store->insert(store->end(), records->begin(), records->end());
    }
  }

private:
  bool m_hasFailed = false;
};

[[nodiscard]] Encoding::KeyGroup StubGroup(FixtureSeed _seed, std::uint32_t _algorithm, std::string_view _purpose) noexcept
{
  const Crypto::Hash256 bytes = FixtureSecret(_seed, _purpose);
  static_assert(sizeof(bytes) == STUB_KEY_BYTES);
  return {.keys = {{.algorithm = _algorithm, .bytes = {bytes.begin(), bytes.end()}}}};
}

[[nodiscard]] std::vector<std::uint8_t> DeviceKeysRecord(Builder& _builder, const Crypto::Hash256& _identity,
                                                         const Crypto::Hash256& _device, const Crypto::Hash256& _certificate,
                                                         const SignerKey& _deviceKey, const SignerKey& _workingKey) noexcept
{
  Encoding::DeviceKeys keys;
  keys.identity = _identity;
  keys.device = _device;
  keys.certificate = _certificate;
  keys.deviceKeys.emplace_back(ED25519, _deviceKey.secret);
  keys.workingKeys.emplace_back(ED25519, _workingKey.secret);
  return _builder.Take(Encoding::WriteDeviceKeys(keys));
}

/// What the caller is handed for each thing it imports: the console, a watch on the merge object, and the merge object
/// itself by its own interface. An import of anything else is one the fixture has nothing for.
[[nodiscard]] std::expected<std::vector<Encoding::ProgramImport>, FixtureFault>
CallerImports(std::span<const std::uint8_t> _caller, const FixtureNames& _names, const Crypto::Hash256& _mergeInterface) noexcept
{
  const auto imports = ImportsOf(_caller);
  if (!imports)
  {
    return std::unexpected(imports.error());
  }
  std::vector<Encoding::ProgramImport> handed;
  for (const ImportedInterface& imported : *imports)
  {
    if (imported.name == "NcConsole")
    {
      handed.emplace_back(Encoding::ConsoleImport{});
    }
    else if (imported.name == "NcWatch")
    {
      handed.emplace_back(Encoding::WatchImport{.object = _names.mergeObject});
    }
    else if (imported.hash == _mergeInterface)
    {
      handed.emplace_back(Encoding::ActiveObjectImport{
        .capability = {.object = _names.mergeObject,
                       .delegation = Encoding::Delegation{.token = _names.callerToken, .hostingDecision = std::nullopt}},
        .interfaceHash = _mergeInterface});
    }
    else
    {
      return std::unexpected(FixtureFault::ComponentRefused);
    }
  }
  return handed;
}

} // namespace

std::expected<FixtureState, FixtureFault> BuildFixture(const FixtureInput& _input) noexcept
{
  const auto mergeInterface = ExportedInterfaceOf(_input.mergeComponent);
  const auto centralInterface = ExportedInterfaceOf(_input.centralComponent);
  if (!mergeInterface || !centralInterface)
  {
    return std::unexpected(FixtureFault::ComponentRefused);
  }
  if (_input.issuedAtSeconds == 0 || _input.issuedAtSeconds > UINT64_MAX / NANOSECONDS_PER_SECOND - LIFETIME_SECONDS)
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  const std::uint64_t issuedAt = _input.issuedAtSeconds * NANOSECONDS_PER_SECOND;
  const std::uint64_t expiresAt = issuedAt + LIFETIME_SECONDS * NANOSECONDS_PER_SECOND;

  Builder builder;
  FixtureState state;
  FixtureNames& names = state.names;
  Records& center = state.centerRecords;
  Records& edge = state.edgeRecords;
  const auto both = {&center, &edge};

  const SignerKey rootOne(FixtureSecret(_input.seed, "root key one"));
  const SignerKey rootTwo(FixtureSecret(_input.seed, "root key two"));
  const SignerKey centerKey(FixtureSecret(_input.seed, "center device key"));
  const SignerKey centerWorking(FixtureSecret(_input.seed, "center working key"));
  const SignerKey edgeKey(FixtureSecret(_input.seed, "edge device key"));
  const SignerKey edgeWorking(FixtureSecret(_input.seed, "edge working key"));

  // ── The key-event log: the inception, the central machine as a home device, the edge as a node on your premises ──

  // Two root keys, as the rules have them, in the order of their names. The first signs what follows.
  const bool isOneFirst = builder.GroupName(rootOne.group) < builder.GroupName(rootTwo.group);
  const SignerKey& root = isOneFirst ? rootOne : rootTwo;
  const SignerKey& otherRoot = isOneFirst ? rootTwo : rootOne;

  Encoding::Inception inception;
  inception.rootKeys = {root.group, otherRoot.group};
  inception.fallbackCommitment = builder.GroupName(StubGroup(_input.seed, FALLBACK_ALGORITHM_STUB, "fallback key"));
  inception.recoveryKey = StubGroup(_input.seed, WRAPPING_ALGORITHM_NONE, "recovery key");
  inception.algorithms = {.signing = {ED25519}, .wrapping = {WRAPPING_ALGORITHM_NONE}};

  const auto addEvent = [&](const Encoding::KeyEvent& _event) noexcept
  {
    const std::vector<std::uint8_t> bytes = builder.Take(Encoding::WriteKeyEvent(_event));
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, bytes);
    builder.Commit(both, {Encoding::KeyEventEntry{.event = bytes}, Encoding::SignatureEntry{.signatures = builder.Sign(root, name)}});
    return name;
  };

  // What a root key signs rests on the event that made it a root key, and names what else its signer had seen (ADR-033).
  names.identity = addEvent({.restsOn = {}, .hadSeen = {}, .body = inception});
  names.centerDevice =
    addEvent({.restsOn = {names.identity},
              .hadSeen = {},
              .body = Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                          .nodePlace = std::nullopt,
                                          .isInteractive = true,
                                          .signingKeys = centerKey.group,
                                          .unwrappingKeys = StubGroup(_input.seed, WRAPPING_ALGORITHM_NONE, "center unwrapping key")}});
  names.edgeDevice =
    addEvent({.restsOn = {names.identity},
              .hadSeen = {names.centerDevice},
              .body = Encoding::AddDevice{.role = Encoding::DeviceRole::Node,
                                          .nodePlace = Encoding::NodePlace::OnPremises,
                                          .isInteractive = false,
                                          .signingKeys = edgeKey.group,
                                          .unwrappingKeys = StubGroup(_input.seed, WRAPPING_ALGORITHM_NONE, "edge unwrapping key")}});
  // What a device signs names the event that made it an heir or the lift it resumes after, and here there is neither.
  const Encoding::LogPosition position;

  // ── One working-key certificate each, signed by the device's own key ──

  const auto addCredential = [&](Encoding::CredentialKind _kind, Crypto::HashKind _hashKind, const std::vector<std::uint8_t>& _bytes,
                                 const SignerKey& _signer) noexcept
  {
    const Crypto::Hash256 name = Crypto::HashOf(_hashKind, _bytes);
    builder.Commit(both, {Encoding::CredentialEntry{.kind = _kind, .credential = _bytes},
                          Encoding::SignatureEntry{.signatures = builder.Sign(_signer, name)}});
    return name;
  };

  const auto certificate = [&](const Crypto::Hash256& _device, const SignerKey& _working, const SignerKey& _deviceKey) noexcept
  {
    const Encoding::WorkingKeyCertificate record{.device = _device,
                                                 .position = position,
                                                 .workingKeys = _working.group,
                                                 .issuedAtNanoseconds = issuedAt,
                                                 .expiresAtNanoseconds = expiresAt};
    return addCredential(Encoding::CredentialKind::WorkingKeyCertificate, Crypto::HashKind::WorkingKeyCertificate,
                         builder.Take(Encoding::WriteWorkingKeyCertificate(record)), _deviceKey);
  };
  names.centerCertificate = certificate(names.centerDevice, centerWorking, centerKey);
  names.edgeCertificate = certificate(names.edgeDevice, edgeWorking, edgeKey);

  // ── The components, which the creations name, so they are in a store before them ──

  builder.Item(both, _input.mergeComponent);
  builder.Item({&center}, _input.centralComponent);
  if (!_input.callerComponent.empty())
  {
    builder.Item({&edge}, _input.callerComponent);
    names.callerComponent = Encoding::NameOfItem(Encoding::ItemKind::Component, _input.callerComponent);
  }

  // ── The task and the two objects, on the central machine's signing chain ──

  const Encoding::SigningDevice signer{.device = names.centerDevice, .certificate = names.centerCertificate};
  Encoding::ItemLink chainEnd;
  const auto create = [&](const Encoding::CreateObject& _creation) noexcept
  {
    const Encoding::Change change{.signer = signer,
                                  .place = {.number = chainEnd.number + 1, .previous = chainEnd.hash},
                                  .position = position,
                                  .delegation = std::nullopt,
                                  .intent = std::nullopt,
                                  .body = _creation};
    const std::vector<std::uint8_t> bytes = builder.Take(Encoding::WriteChange(change));
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, bytes);
    chainEnd = {.number = change.place.number, .hash = Encoding::LinkOf(signer.device, change.place, name)};
    // A signature on an item with a place is made over its link (ADR-043).
    builder.Commit(
      both, {Encoding::ChangeEntry{.change = bytes}, Encoding::SignatureEntry{.signatures = builder.Sign(centerWorking, chainEnd.hash)}});
    return name;
  };

  const Encoding::DecidedByOneDevice decidedByCenter{.device = names.centerDevice};
  names.task = create({.mode = decidedByCenter, .objectType = OBJECT_TYPE_TASK, .owningTask = std::nullopt, .binding = std::nullopt});
  names.mergeObject =
    create({.mode = Encoding::MergeMode{},
            .objectType = OBJECT_TYPE_COUNTER,
            .owningTask = names.task,
            .binding = Encoding::ActiveBinding{.component = Encoding::NameOfItem(Encoding::ItemKind::Component, _input.mergeComponent),
                                               .exportedInterface = *mergeInterface}});
  names.centralObject =
    create({.mode = decidedByCenter,
            .objectType = OBJECT_TYPE_CENTRAL,
            .owningTask = names.task,
            .binding = Encoding::ActiveBinding{.component = Encoding::NameOfItem(Encoding::ItemKind::Component, _input.centralComponent),
                                               .exportedInterface = *centralInterface}});

  // ── Who may host, decided by the task's deciding device ──

  const auto host = [&](const Crypto::Hash256& _object, const Crypto::Hash256& _device) noexcept
  {
    const Encoding::HostingDecision decision{.object = _object,
                                             .host = _device,
                                             .task = names.task,
                                             .signer = signer,
                                             .position = position,
                                             .issuedAtNanoseconds = issuedAt,
                                             .expiresAtNanoseconds = expiresAt};
    (void)addCredential(Encoding::CredentialKind::HostingDecision, Crypto::HashKind::HostingDecision,
                        builder.Take(Encoding::WriteHostingDecision(decision)), centerWorking);
  };
  host(names.mergeObject, names.centerDevice);
  host(names.mergeObject, names.edgeDevice);
  host(names.centralObject, names.centerDevice);

  // ── The two capabilities that are used: the caller's, and the merge object's on the central one ──

  const auto token = [&](const Encoding::Principal& _holder, const Crypto::Hash256& _object) noexcept
  {
    const Encoding::Token record{.issuer = {.kind = Encoding::PrincipalKind::Device, .name = names.centerDevice},
                                 .signer = signer,
                                 .authority = std::nullopt,
                                 .holder = _holder,
                                 .target = {.kind = Encoding::TargetKind::Object, .name = _object},
                                 .rights = Encoding::RIGHT_INVOKE,
                                 .caveats = {},
                                 .issuedAtNanoseconds = issuedAt,
                                 .expiresAtNanoseconds = expiresAt};
    return addCredential(Encoding::CredentialKind::Token, Crypto::HashKind::Token, builder.Take(Encoding::WriteToken(record)),
                         centerWorking);
  };
  names.callerToken = token({.kind = Encoding::PrincipalKind::Device, .name = names.edgeDevice}, names.mergeObject);
  names.objectToken = token({.kind = Encoding::PrincipalKind::ActiveObject, .name = names.mergeObject}, names.centralObject);

  // ── The caller, which the edge's runtime starts by itself ──

  if (!_input.callerComponent.empty())
  {
    auto imports = CallerImports(_input.callerComponent, names, *mergeInterface);
    if (!imports)
    {
      return std::unexpected(imports.error());
    }
    const Encoding::StartedPrograms programs{
      .programs = {{.component = Encoding::NameOfItem(Encoding::ItemKind::Component, _input.callerComponent),
                    .storedFor = names.mergeObject,
                    .holder = {.kind = Encoding::PrincipalKind::Device, .name = names.edgeDevice},
                    .arguments = {},
                    .imports = std::move(*imports)}}};
    builder.Commit({&edge}, {Encoding::KeptValueEntry{.service = Encoding::KeepingService::Runtime,
                                                      .name = Encoding::STARTED_PROGRAMS_NAME,
                                                      .value = builder.Take(Encoding::WriteStartedPrograms(programs))}});
  }

  // ── Each device's keys, which only its broker is shown ──

  const auto keepKeys = [&](Records& _store, const Crypto::Hash256& _device, const Crypto::Hash256& _certificate,
                            const SignerKey& _deviceKey, const SignerKey& _workingKey) noexcept
  {
    builder.Commit({&_store}, {Encoding::KeptValueEntry{
                                .service = Encoding::KeepingService::Broker,
                                .name = Encoding::KEPT_DEVICE_KEYS,
                                .value = DeviceKeysRecord(builder, names.identity, _device, _certificate, _deviceKey, _workingKey)}});
  };
  keepKeys(center, names.centerDevice, names.centerCertificate, centerKey, centerWorking);
  keepKeys(edge, names.edgeDevice, names.edgeCertificate, edgeKey, edgeWorking);

  if (builder.HasFailed())
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  return state;
}

} // namespace Neuron::FixtureCore
