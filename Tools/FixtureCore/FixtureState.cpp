// Tools/FixtureCore/FixtureState.cpp
//
// Every write below goes through a Builder that keeps the first fault: once one record could not be written, the
// later ones are not tried, and the fault is what BuildFixture answers.
#include "pch.h"
#include "Tools/FixtureCore/FixtureState.h"
#include "Crypto/HashKind.h"
#include "Crypto/KeyWrap.h"
#include "Crypto/SigningKey.h"
#include "Crypto/XWing.h"
#include "Encoding/AppManifest.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Encoding/Approval.h"
#include "Encoding/Change.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/EpochKey.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/Manifest.h"
#include "Encoding/SigningChain.h"
#include "Encoding/StartedPrograms.h"
#include "Encoding/Token.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "RuntimeServiceCore/AppLinks.h"
#include "AppPackage/AppPublication.h"
#include "RuntimeServiceCore/ContentSeal.h"
#include "RuntimeServiceCore/RuntimeCore.h"
#include "Runtime/ComponentShape.h"
#include "Tools/FixtureCore/ComponentInterface.h"
#include "Tools/FixtureCore/OwnerBox.h"

#include <algorithm>
#include <array>
#include <expected>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace Neuron::FixtureCore
{

namespace
{

using Records = std::vector<std::vector<std::uint8_t>>;

constexpr std::uint64_t NANOSECONDS_PER_SECOND = 1'000'000'000;
constexpr std::uint32_t ED25519 = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519);
constexpr std::uint32_t SECURITY_KEY_P256 = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SecurityKeyP256); // for root keys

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
    return Sign({&_signer}, _subject);
  }
  /// The same with a signature by each signer, in the order of their groups' names.
  [[nodiscard]] std::vector<std::uint8_t> Sign(std::initializer_list<const SignerKey*> _signers, const Crypto::Hash256& _subject) noexcept
  {
    Encoding::SignatureRecord record{.subject = _subject, .groups = {}};
    for (const SignerKey* signer : _signers)
    {
      std::vector<std::uint8_t> signature(signer->key.SignatureBytes());
      if (!signer->key.Sign(_subject, signature))
      {
        m_hasFailed = true;
        return {};
      }
      record.groups.push_back(
        {.keyGroup = GroupName(signer->group), .signatures = {{.algorithm = ED25519, .bytes = std::move(signature)}}});
    }
    std::ranges::sort(record.groups, {}, &Encoding::GroupSignature::keyGroup);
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

  /// One item, put whole into each of the stores given. Answers with its name.
  Crypto::Hash256 Item(std::initializer_list<Records*> _stores, Encoding::ItemKind _kind, std::span<const std::uint8_t> _item) noexcept
  {
    const auto records = Encoding::WriteItem(_kind, _item);
    if (!records)
    {
      m_hasFailed = true;
      return {};
    }
    for (Records* store : _stores)
    {
      store->insert(store->end(), records->begin(), records->end());
    }
    return Encoding::NameOfItem(_kind, _item);
  }

private:
  bool m_hasFailed = false;
};

/// A key that object keys are wrapped for (ADR-039), made from the seed like every key of a fixture. Whoever has the
/// seed has it, so a fixture's installation holds nothing that is secret.
struct UnwrappingKey
{
  explicit UnwrappingKey(const Crypto::Hash256& _seed) noexcept
    : seed(_seed),
      key(seed)
  {
    const auto publicKey = key.PublicKey();
    group = {.keys = {{.algorithm = Crypto::WRAP_ALGORITHM_XWING, .bytes = {publicKey.begin(), publicKey.end()}}}};
  }

  Crypto::Hash256 seed;
  Crypto::XWingPrivateKey key;
  Encoding::KeyGroup group;
};
static_assert(sizeof(Crypto::Hash256) == Crypto::XWING_SEED_BYTES);

/// A device's keys as its broker keeps them: under a lock (ADR-144), and the lock is a stand-in's, which the broker
/// opens by itself, or with `_typed` one that opens when somebody types that at the lock page. The record key and the salt come from the seed like everything else, so nothing here is secret.
[[nodiscard]] std::vector<std::uint8_t> DeviceKeysRecord(Builder& _builder, const Crypto::Hash256& _identity,
                                                         const Crypto::Hash256& _device, const Crypto::Hash256& _certificate,
                                                         const SignerKey& _deviceKey, const SignerKey& _workingKey,
                                                         const UnwrappingKey& _unwrappingKey, const Crypto::Hash256& _recordKey,
                                                         const Crypto::Hash256& _salt, std::string_view _typed) noexcept
{
  Encoding::DeviceKeys keys;
  keys.identity = _identity;
  keys.device = _device;
  keys.certificate = _certificate;
  keys.deviceKeys.emplace_back(ED25519, _deviceKey.secret);
  keys.workingKeys.emplace_back(ED25519, _workingKey.secret);
  keys.unwrappingKeys.emplace_back(Crypto::WRAP_ALGORITHM_XWING, _unwrappingKey.seed);
  Encoding::RecordKey recordKey;
  std::ranges::copy(_recordKey, recordKey.Fill().begin());
  const auto machine = Encoding::NameOf(_deviceKey.group);
  const std::vector<std::uint8_t> typed(_typed.begin(), _typed.end()); // of a fixture: everybody knows it
  return _builder.Take(machine ? Encoding::WriteUnderStandIn(*machine, keys, recordKey, _salt, typed)
                               : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(machine.error())));
}

/// What the caller is handed for each thing it imports: the console, a watch on the merge object, and the merge object
/// itself by its own interface. An import of anything else is one the fixture has nothing for.
[[nodiscard]] std::expected<std::vector<Encoding::ProgramImport>, FixtureFault>
CallerImports(std::span<const std::uint8_t> _caller, const FixtureNames& _names, const Crypto::Hash256& _token,
              const Crypto::Hash256& _mergeInterface) noexcept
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
        .capability = {.object = _names.mergeObject, .delegation = Encoding::Delegation{.token = _token, .hostingDecision = std::nullopt}},
        .interfaceHash = _mergeInterface});
    }
    else
    {
      return std::unexpected(FixtureFault::ComponentRefused);
    }
  }
  return handed;
}

/// The app of every component given, with its links, and the content of each chunk of the version that publishes it.
[[nodiscard]] std::expected<std::vector<std::vector<std::uint8_t>>, FixtureFault> ContentsOfApp(const FixtureInput& _input) noexcept
{
  std::vector<std::span<const std::uint8_t>> files{_input.mergeComponent, _input.centralComponent};
  if (!_input.callerComponent.empty())
  {
    files.push_back(_input.callerComponent);
  }
  files.insert(files.end(), _input.helperComponents.begin(), _input.helperComponents.end());

  std::vector<RuntimeServiceCore::ComponentToPublish> components;
  components.reserve(files.size());
  for (const std::span<const std::uint8_t> file : files)
  {
    auto shape = Runtime::ReadComponentShape(file);
    if (!shape)
    {
      return std::unexpected(FixtureFault::ComponentRefused);
    }
    components.push_back({.file = file, .shape = std::move(*shape)});
  }
  const std::vector<PCode::InterfaceShape> known = RuntimeServiceCore::KnownInterfaces(RuntimeServiceCore::StandardInterfaces());
  std::vector<std::size_t> order;
  Encoding::AppManifest manifest = RuntimeServiceCore::DescribeApp(
    {.name = "Demonstrator", .mark = FixtureSecret(_input.seed, "the app's mark"), .version = 1}, components, known, order);
  std::vector<std::span<const std::uint8_t>> builds;
  builds.reserve(order.size());
  for (const std::size_t place : order)
  {
    builds.push_back(components[place].file);
  }
  if (RuntimeServiceCore::CheckLinks(manifest, known) != RuntimeServiceCore::LinkFault::None)
  {
    return std::unexpected(FixtureFault::ComponentRefused);
  }
  if (_input.flaw == AppFlaw::LinkToTheWrongExporter && !manifest.links.empty())
  {
    // No component exports what it imports, so the importer itself is always a wrong end.
    manifest.links.front().exporter = manifest.links.front().importer;
  }
  auto contents = AppPackage::ComposePublication(manifest, std::nullopt, builds);
  if (!contents)
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  return std::move(*contents);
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
  const auto contents = ContentsOfApp(_input);
  if (!contents)
  {
    return std::unexpected(contents.error());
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
  const bool hasEdge = !_input.centerOnlySeed;
  const FixtureSeed deviceSeed = _input.centerOnlySeed.value_or(_input.seed);
  const SignerKey centerKey(FixtureSecret(deviceSeed, "center device key"));
  const SignerKey centerWorking(FixtureSecret(deviceSeed, "center working key"));
  const SignerKey edgeKey(FixtureSecret(_input.seed, "edge device key"));
  const SignerKey edgeWorking(FixtureSecret(_input.seed, "edge working key"));
  const UnwrappingKey centerUnwrapping(FixtureSecret(deviceSeed, "center unwrapping key"));
  const UnwrappingKey edgeUnwrapping(FixtureSecret(_input.seed, "edge unwrapping key"));
  // The key that opens every object's key when all devices are lost. Nothing in a fixture keeps its secret half.
  const UnwrappingKey recovery(FixtureSecret(_input.seed, "recovery key"));

  // ── The key-event log: the inception, the central machine as a home device, the edge as a node on your premises ──

  // Two root keys, as the rules have them, in the order of their names. The first signs what follows.
  const bool isOneFirst = builder.GroupName(rootOne.group) < builder.GroupName(rootTwo.group);
  const SignerKey& root = isOneFirst ? rootOne : rootTwo;
  const SignerKey& otherRoot = isOneFirst ? rootTwo : rootOne;

  Encoding::Inception inception;
  inception.rootKeys = {root.group, otherRoot.group};
  // The fallback key is committed to by the name of its group. It is one key for every fixture (FixtureKeys.h), and
  // what plays its holder is in OwnerBox.h.
  inception.fallbackCommitment = builder.GroupName(FallbackKeyGroup());
  inception.recoveryKey = recovery.group;
  inception.algorithms = {.signing = {ED25519, SECURITY_KEY_P256}, .wrapping = {Crypto::WRAP_ALGORITHM_XWING}};

  const auto addEvent = [&](const Encoding::KeyEvent& _event) noexcept
  {
    const std::vector<std::uint8_t> bytes = builder.Take(Encoding::WriteKeyEvent(_event));
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, bytes);
    builder.Commit(both, {Encoding::KeyEventEntry{.event = bytes}, Encoding::SignatureEntry{.signatures = builder.Sign(root, name)}});
    return name;
  };

  // What a root key signs rests on the event that made it a root key, and names what else its signer had seen (ADR-033).
  names.identity = addEvent({.restsOn = {}, .hadSeen = {}, .body = inception});
  names.centerDevice = addEvent({.restsOn = {names.identity},
                                 .hadSeen = {},
                                 .body = Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                             .nodePlace = std::nullopt,
                                                             .isInteractive = true,
                                                             .signingKeys = centerKey.group,
                                                             .unwrappingKeys = centerUnwrapping.group}});
  if (hasEdge)
  {
    const Encoding::DeviceRole ownedRole = _input.isEdgeCache ? Encoding::DeviceRole::Cache : Encoding::DeviceRole::Home;
    names.edgeDevice =
      addEvent({.restsOn = {names.identity},
                .hadSeen = {names.centerDevice},
                .body = Encoding::AddDevice{.role = _input.isEdgeHome ? ownedRole : Encoding::DeviceRole::Node,
                                            .nodePlace = _input.isEdgeHome ? std::nullopt : std::optional(Encoding::NodePlace::OnPremises),
                                            .isInteractive = _input.isEdgeHome,
                                            .signingKeys = edgeKey.group,
                                            .unwrappingKeys = edgeUnwrapping.group}});
  }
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
  if (hasEdge)
  {
    names.edgeCertificate = certificate(names.edgeDevice, edgeWorking, edgeKey);
  }

  // ── The task, the app and the two objects, on the central machine's signing chain ──

  struct Chain
  {
    Encoding::SigningDevice signer;
    const SignerKey& key;
    Encoding::ItemLink end;
  };
  Chain centerChain{.signer = {.device = names.centerDevice, .certificate = names.centerCertificate}, .key = centerWorking, .end = {}};
  Chain edgeChain{.signer = {.device = names.edgeDevice, .certificate = names.edgeCertificate}, .key = edgeWorking, .end = {}};
  const Encoding::SigningDevice signer = centerChain.signer;

  const auto append = [&](Chain& _chain, const std::variant<Encoding::CreateObject, Encoding::WriteObject>& _body) noexcept
  {
    const Encoding::Change change{.signer = _chain.signer,
                                  .place = {.number = _chain.end.number + 1, .previous = _chain.end.hash},
                                  .position = position,
                                  .delegation = std::nullopt,
                                  .intent = std::nullopt,
                                  .body = _body};
    const std::vector<std::uint8_t> bytes = builder.Take(Encoding::WriteChange(change));
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, bytes);
    _chain.end = {.number = change.place.number,
                  .hash = Encoding::LinkOf(_chain.signer.device, change.place, Encoding::LinkKind::Change, name)};
    // A signature on an item with a place is made over its link (ADR-043).
    builder.Commit(
      both, {Encoding::ChangeEntry{.change = bytes}, Encoding::SignatureEntry{.signatures = builder.Sign(_chain.key, _chain.end.hash)}});
    return name;
  };
  const auto create = [&](const Encoding::CreateObject& _creation) noexcept { return append(centerChain, _creation); };

  const Encoding::DecidedByOneDevice decidedByCenter{.device = names.centerDevice};
  names.task = create({.mode = decidedByCenter, .objectType = OBJECT_TYPE_TASK, .owningTask = std::nullopt, .binding = std::nullopt});
  names.app =
    create({.mode = Encoding::MergeMode{}, .objectType = Encoding::APP_OBJECT_TYPE, .owningTask = names.task, .binding = std::nullopt});

  // The task is marked not sensitive, by a root key and the device that decides it (ADR-086), for as long as the
  // installation lasts. So the edge may host its objects.
  const std::vector<std::uint8_t> approval = builder.Take(Encoding::WriteApproval({.task = names.task,
                                                                                   .approvedBy = builder.GroupName(root.group),
                                                                                   .signer = signer,
                                                                                   .position = position,
                                                                                   .issuedAtNanoseconds = issuedAt,
                                                                                   .after = {},
                                                                                   .body = Encoding::MarkNotSensitive{}}));
  names.approval = Crypto::HashOf(Crypto::HashKind::Approval, approval);
  builder.Commit(both, {Encoding::CredentialEntry{.kind = Encoding::CredentialKind::Approval, .credential = approval},
                        Encoding::SignatureEntry{.signatures = builder.Sign({&root, &centerWorking}, names.approval)}});

  // Who may host, decided by the task's deciding device.

  const auto host = [&](const Crypto::Hash256& _object, const Crypto::Hash256& _device) noexcept
  {
    const Encoding::HostingDecision decision{.object = _object,
                                             .host = _device,
                                             .task = names.task,
                                             .signer = signer,
                                             .position = position,
                                             .issuedAtNanoseconds = issuedAt,
                                             .expiresAtNanoseconds = expiresAt,
                                             .after = {},
                                             .approval = _device == names.edgeDevice && !_input.isEdgeHome ? std::optional(names.approval)
                                                                                                           : std::nullopt,
                                             .renewalOf = std::nullopt};
    return addCredential(Encoding::CredentialKind::HostingDecision, Crypto::HashKind::HostingDecision,
                         builder.Take(Encoding::WriteHostingDecision(decision)), centerWorking);
  };

  // Its one version, whose signature by the central machine is yours (ADR-096).
  Chain& publisher = _input.flaw == AppFlaw::SignedByTheNode ? edgeChain : centerChain;

  // The epoch the version is written in (ADR-049, ADR-072): its key is wrapped for both machines, which host the app,
  // and for the recovery key. A broker does the same when a device writes; here the key and what a wrap draws come from
  // the seed, so that the same seed gives the same installation.
  std::vector<Crypto::Hash256> appHosting{host(names.app, names.centerDevice)};
  if (hasEdge)
  {
    appHosting.push_back(host(names.app, names.edgeDevice));
  }
  std::ranges::sort(appHosting);
  Encoding::EpochKey appKey;
  std::ranges::copy(FixtureSecret(deviceSeed, "app epoch key"), appKey.Fill().begin());
  Encoding::EpochRecord epoch{.head = {.object = names.app,
                                       .signer = publisher.signer,
                                       .place = {.number = publisher.end.number + 1, .previous = publisher.end.hash},
                                       .position = position,
                                       .hostingDecisions = std::move(appHosting),
                                       .keyCommitment = Crypto::CommitToEpochKey(appKey)},
                              .recovery = {},
                              .readers = {}};
  const auto wrapContext = Encoding::WrapContextOf(epoch.head);
  const auto wrapFor = [&](const Encoding::KeyGroup& _reader, std::string_view _purpose) noexcept
  {
    std::array<std::uint8_t, Crypto::XWING_RANDOM_BYTES> drawn{};
    const Crypto::Hash256 first = FixtureSecret(deviceSeed, std::string(_purpose) + ", one");
    const Crypto::Hash256 second = FixtureSecret(deviceSeed, std::string(_purpose) + ", two");
    std::ranges::copy(second, std::ranges::copy(first, drawn.begin()).out);
    auto wrap = wrapContext ? Encoding::WrapEpochKey(*wrapContext, _reader, appKey, drawn) : std::nullopt;
    if (!wrap)
    {
      static_cast<void>(builder.Take(std::unexpected(Encoding::EncodingFault::Truncated)));
      return Encoding::WrappedKey{};
    }
    return std::move(*wrap);
  };
  epoch.recovery = wrapFor(recovery.group, "app epoch wrap for the recovery key");
  epoch.readers = {wrapFor(centerUnwrapping.group, "app epoch wrap for the center")};
  if (hasEdge)
  {
    epoch.readers.push_back(wrapFor(edgeUnwrapping.group, "app epoch wrap for the edge"));
  }
  std::ranges::sort(epoch.readers, {}, &Encoding::WrappedKey::keyGroup);
  const std::vector<std::uint8_t> epochBytes = builder.Take(Encoding::WriteEpochRecord(epoch));
  const Crypto::Hash256 epochName = builder.Item(both, Encoding::ItemKind::EpochRecord, epochBytes);
  names.appEpoch = epochName;
  // The record is an item of its signer's chain, as a change is: the store holds its link and the signature over it.
  const Encoding::ChainLinkEntry epochLink{.device = publisher.signer.device,
                                           .link = {.number = epoch.head.place.number,
                                                    .kind = Encoding::LinkKind::EpochRecord,
                                                    .item = epochName,
                                                    .previous = epoch.head.place.previous}};
  publisher.end = {.number = epoch.head.place.number,
                   .hash = Encoding::LinkOf(publisher.signer.device, epoch.head.place, Encoding::LinkKind::EpochRecord, epochName)};
  builder.Commit(both, {epochLink, Encoding::SignatureEntry{.signatures = builder.Sign(publisher.key, publisher.end.hash)}});
  Encoding::Manifest version{.object = names.app,
                             .device = publisher.signer.device,
                             .number = publisher.end.number + 1,
                             .objectType = Encoding::APP_OBJECT_TYPE,
                             .contentVersion = Encoding::APP_CONTENT_VERSION,
                             .chunks = {}};
  for (const std::vector<std::uint8_t>& content : *contents)
  {
    const auto chunk = RuntimeServiceCore::SealContent(appKey, epochName, publisher.signer.device, content);
    if (!chunk)
    {
      return std::unexpected(FixtureFault::NotEncoded);
    }
    version.chunks.push_back(
      {.address = builder.Item(both, Encoding::ItemKind::Chunk, *chunk), .epoch = epochName, .writer = publisher.signer.device});
  }
  const Crypto::Hash256 manifest = builder.Item(both, Encoding::ItemKind::Manifest, builder.Take(Encoding::WriteManifest(version)));
  (void)append(publisher, Encoding::WriteObject{.object = names.app, .follows = {names.app}, .manifest = manifest});

  names.mergeObject =
    create({.mode = Encoding::MergeMode{},
            .objectType = OBJECT_TYPE_COUNTER,
            .owningTask = names.task,
            .binding = Encoding::ActiveBinding{.app = names.app,
                                               .component = Encoding::NameOfItem(Encoding::ItemKind::Component, _input.mergeComponent),
                                               .exportedInterface = *mergeInterface}});
  names.centralObject =
    create({.mode = decidedByCenter,
            .objectType = OBJECT_TYPE_CENTRAL,
            .owningTask = names.task,
            .binding = Encoding::ActiveBinding{.app = names.app,
                                               .component = Encoding::NameOfItem(Encoding::ItemKind::Component, _input.centralComponent),
                                               .exportedInterface = *centralInterface},
            .isEachVersionWhole = _input.isCentralWhole});

  // ── Who may host the two objects, decided by the task's deciding device ──

  (void)host(names.mergeObject, names.centerDevice);
  if (hasEdge)
  {
    (void)host(names.mergeObject, names.edgeDevice);
  }
  (void)host(names.centralObject, names.centerDevice);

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
  if (hasEdge)
  {
    names.callerToken = token({.kind = Encoding::PrincipalKind::Device, .name = names.edgeDevice}, names.mergeObject);
  }
  names.objectToken = token({.kind = Encoding::PrincipalKind::ActiveObject, .name = names.mergeObject}, names.centralObject);

  // ── The caller, which the edge's runtime starts by itself. The central one's does too where both ways are shown, and
  // where someone sits at each ──

  if (!_input.callerComponent.empty())
  {
    names.callerComponent = Encoding::NameOfItem(Encoding::ItemKind::Component, _input.callerComponent);
    const auto startCaller = [&](Records& _store, const Crypto::Hash256& _device, const Crypto::Hash256& _token,
                                 std::string_view _part) noexcept -> std::expected<void, FixtureFault>
    {
      auto imports = CallerImports(_input.callerComponent, names, _token, *mergeInterface);
      if (!imports)
      {
        return std::unexpected(imports.error());
      }
      std::vector<std::uint8_t> arguments;
      if (!_part.empty())
      {
        // One argument, ended by a zero byte.
        arguments.assign(_part.begin(), _part.end());
        arguments.push_back(0);
      }
      const Encoding::StartedPrograms programs{.programs = {{.component = *names.callerComponent,
                                                             .app = names.app,
                                                             .holder = {.kind = Encoding::PrincipalKind::Device, .name = _device},
                                                             .arguments = std::move(arguments),
                                                             .imports = std::move(*imports)}}};
      builder.Commit({&_store}, {Encoding::KeptValueEntry{.service = Encoding::KeepingService::Runtime,
                                                          .name = Encoding::STARTED_PROGRAMS_NAME,
                                                          .value = builder.Take(Encoding::WriteStartedPrograms(programs))}});
      return {};
    };
    const auto asked = ImportsOf(_input.callerComponent);
    // A view is no program that starts by itself. It is found in what the app published, once a person opens it (ADR-128).
    const bool isView = asked && std::ranges::contains(*asked, "NcView", &ImportedInterface::name);
    if (hasEdge && !isView)
    {
      if (auto started = startCaller(edge, names.edgeDevice, names.callerToken, _input.isBothWays ? "second" : ""); !started)
      {
        return std::unexpected(started.error());
      }
    }
    if (_input.isBothWays || _input.isEdgeHome)
    {
      const Crypto::Hash256 centerToken = token({.kind = Encoding::PrincipalKind::Device, .name = names.centerDevice}, names.mergeObject);
      if (auto started = isView ? std::expected<void, FixtureFault>{}
                                : startCaller(center, names.centerDevice, centerToken, _input.isBothWays ? "first" : "");
          !started)
      {
        return std::unexpected(started.error());
      }
    }
  }

  // ── Each device's keys, which only its broker is shown ──

  const auto keepKeys = [&](Records& _store, const Crypto::Hash256& _device, const Crypto::Hash256& _certificate,
                            const SignerKey& _deviceKey, const SignerKey& _workingKey, const UnwrappingKey& _unwrappingKey,
                            std::string_view _recordKey, std::string_view _salt, std::string_view _typed) noexcept
  {
    builder.Commit({&_store},
                   {Encoding::KeptValueEntry{.service = Encoding::KeepingService::Broker,
                                             .name = Encoding::KEPT_DEVICE_KEYS,
                                             .value = DeviceKeysRecord(builder, names.identity, _device, _certificate, _deviceKey,
                                                                       _workingKey, _unwrappingKey, FixtureSecret(_input.seed, _recordKey),
                                                                       FixtureSecret(_input.seed, _salt), _typed)}});
  };
  keepKeys(center, names.centerDevice, names.centerCertificate, centerKey, centerWorking, centerUnwrapping, "center lock record key",
           "center lock salt", _input.centerLockTyped);
  if (hasEdge)
  {
    keepKeys(edge, names.edgeDevice, names.edgeCertificate, edgeKey, edgeWorking, edgeUnwrapping, "edge lock record key", "edge lock salt",
             {});
  }

  // ── The recovery key's private half, locked once for each root key, on the home device (ADR-136) ──
  //
  // Under stand-in secrets, which say that they are: whoever has the seed has them, like every key here.
  {
    Encoding::RecoveryKeyLocks locks{.identity = names.identity, .recoveryKey = builder.GroupName(recovery.group), .locks = {}};
    const auto lock = [&](const SignerKey& _rootKey, std::string_view _secret, std::string_view _salt) noexcept
    {
      const Crypto::Hash256 secret = FixtureSecret(_input.seed, _secret);
      auto made = Encoding::LockRecoveryKey(locks.identity, locks.recoveryKey, builder.GroupName(_rootKey.group),
                                            Encoding::LockSecretKind::StandIn, FixtureSecret(_input.seed, _salt), secret, recovery.seed);
      if (made)
      {
        locks.locks.push_back(std::move(*made));
      }
    };
    lock(rootOne, LOCK_SECRET_OF_ROOT_KEY_ONE, "recovery key lock salt, root key one");
    lock(rootTwo, LOCK_SECRET_OF_ROOT_KEY_TWO, "recovery key lock salt, root key two");
    std::ranges::sort(locks.locks, {}, &Encoding::RecoveryKeyLock::rootKey);
    builder.Commit({&center}, {Encoding::KeptValueEntry{.service = Encoding::KeepingService::Broker,
                                                        .name = Encoding::KEPT_RECOVERY_KEY_LOCKS,
                                                        .value = builder.Take(Encoding::WriteRecoveryKeyLocks(locks))}});
  }

  if (builder.HasFailed())
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  if (!hasEdge)
  {
    edge.clear(); // what both were given
  }
  return state;
}

std::expected<std::vector<std::vector<std::uint8_t>>, FixtureFault> GrantJoinedDevice(const JoinedGrantInput& _input) noexcept
{
  if (_input.issuedAtNanoseconds == 0 || _input.issuedAtNanoseconds > UINT64_MAX - LIFETIME_SECONDS * NANOSECONDS_PER_SECOND)
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  const std::uint64_t expiresAt = _input.issuedAtNanoseconds + LIFETIME_SECONDS * NANOSECONDS_PER_SECOND;
  Builder builder;
  Records records;
  const SignerKey working(_input.workingSecret);
  const auto add = [&](Encoding::CredentialKind _kind, Crypto::HashKind _hashKind, const std::vector<std::uint8_t>& _bytes) noexcept
  {
    const Crypto::Hash256 name = Crypto::HashOf(_hashKind, _bytes);
    builder.Commit({&records}, {Encoding::CredentialEntry{.kind = _kind, .credential = _bytes},
                                Encoding::SignatureEntry{.signatures = builder.Sign(working, name)}});
  };
  std::vector<Crypto::Hash256> hosted{_input.app, _input.mergeObject};
  if (_input.centralObject)
  {
    hosted.push_back(*_input.centralObject);
  }
  for (const Crypto::Hash256& object : hosted)
  {
    const Encoding::HostingDecision decision{.object = object,
                                             .host = _input.device,
                                             .task = _input.task,
                                             .signer = _input.signer,
                                             .position = _input.position,
                                             .issuedAtNanoseconds = _input.issuedAtNanoseconds,
                                             .expiresAtNanoseconds = expiresAt,
                                             .after = {},
                                             .approval = std::nullopt,
                                             .renewalOf = std::nullopt};
    add(Encoding::CredentialKind::HostingDecision, Crypto::HashKind::HostingDecision,
        builder.Take(Encoding::WriteHostingDecision(decision)));
  }
  const auto give = [&](const Encoding::Principal& _holder, const Crypto::Hash256& _object) noexcept
  {
    const Encoding::Token token{.issuer = {.kind = Encoding::PrincipalKind::Device, .name = _input.signer.device},
                                .signer = _input.signer,
                                .authority = std::nullopt,
                                .holder = _holder,
                                .target = {.kind = Encoding::TargetKind::Object, .name = _object},
                                .rights = Encoding::RIGHT_INVOKE,
                                .caveats = {},
                                .issuedAtNanoseconds = _input.issuedAtNanoseconds,
                                .expiresAtNanoseconds = expiresAt};
    add(Encoding::CredentialKind::Token, Crypto::HashKind::Token, builder.Take(Encoding::WriteToken(token)));
  };
  give({.kind = Encoding::PrincipalKind::Device, .name = _input.device}, _input.mergeObject);
  if (_input.centralObject)
  {
    give({.kind = Encoding::PrincipalKind::ActiveObject, .name = _input.mergeObject}, *_input.centralObject);
  }
  if (builder.HasFailed())
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  return records;
}

std::expected<std::vector<std::uint8_t>, FixtureFault>
StartCallerAtJoinedDevice(std::span<const std::uint8_t> _mergeComponent, std::span<const std::uint8_t> _callerComponent,
                          const Crypto::Hash256& _app, const Crypto::Hash256& _mergeObject, const Crypto::Hash256& _device,
                          const Crypto::Hash256& _token, std::uint64_t _run) noexcept
{
  const auto mergeInterface = ExportedInterfaceOf(_mergeComponent);
  if (!mergeInterface || _callerComponent.empty())
  {
    return std::unexpected(FixtureFault::ComponentRefused);
  }
  FixtureNames names;
  names.mergeObject = _mergeObject;
  auto imports = CallerImports(_callerComponent, names, _token, *mergeInterface);
  if (!imports)
  {
    return std::unexpected(imports.error());
  }
  // One argument, ended by a zero byte. The caller knows no word like it, and takes it for none.
  const std::string run = "run " + std::to_string(_run);
  std::vector<std::uint8_t> arguments(run.begin(), run.end());
  arguments.push_back(0);
  Builder builder;
  Records records;
  const Encoding::StartedPrograms programs{.programs = {{.component = Encoding::NameOfItem(Encoding::ItemKind::Component, _callerComponent),
                                                         .app = _app,
                                                         .holder = {.kind = Encoding::PrincipalKind::Device, .name = _device},
                                                         .arguments = std::move(arguments),
                                                         .imports = std::move(*imports)}}};
  builder.Commit({&records}, {Encoding::KeptValueEntry{.service = Encoding::KeepingService::Runtime,
                                                       .name = Encoding::STARTED_PROGRAMS_NAME,
                                                       .value = builder.Take(Encoding::WriteStartedPrograms(programs))}});
  if (builder.HasFailed())
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  return std::move(records.front());
}

} // namespace Neuron::FixtureCore
