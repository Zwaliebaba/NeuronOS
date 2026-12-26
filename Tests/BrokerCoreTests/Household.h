// Tests/BrokerCoreTests/Household.h
//
// An identity made for the tests, with every key in it: two root keys, a home machine at the center, a node at the edge
// and a laptop, and one task whose objects they work on. It is made with the real encodings and real signatures, so a
// test changes one thing and sees what the broker makes of it.
//
// The task is marked not sensitive, by a root key of the tests, so that the edge may host its objects. What becomes of a
// task that is sensitive is for the tests of approvals.
#pragma once

#include "BrokerCore/KeyLog.h"
#include "CppUnitTest.h"
#include "Crypto/Hash256.h"
#include "Crypto/HashKind.h"
#include "Crypto/SigningKey.h"
#include "Crypto/XWing.h"
#include "Encoding/Approval.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Change.h"
#include "Encoding/Credentials.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SigningChain.h"
#include "Encoding/Token.h"
#include "Encoding/WorkingKeyCertificate.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCoreTests
{

using Bytes = std::vector<std::uint8_t>;
using Crypto::Hash256;
using Encoding::Credential;
using Encoding::Principal;
using Encoding::PrincipalKind;

inline constexpr std::uint64_t SECOND = 1'000'000'000;
inline constexpr std::uint64_t HOUR = 3600 * SECOND;
inline constexpr std::uint64_t DAY = 24 * HOUR;
/// What the simulated machines' wall clocks say at the start.
inline constexpr std::uint64_t WALL_START = 1'800'000'000 * SECOND;

inline constexpr std::size_t CENTER = 0;
inline constexpr std::size_t EDGE = 1;
inline constexpr std::size_t LAPTOP = 2;
inline constexpr std::size_t DEVICE_COUNT = 3;

/// A key of the tests, by a number.
///
/// What a number's key is, is worked out once in a run of the suite and kept: the same seed is always the same key, and
/// the same key signs the same hash with the same bytes (RFC 8032), so a test gets the bytes it would have got by
/// working them out again. Every one of them is made by the real signer. The broker under test keeps nothing here, and
/// checks every signature itself.
class TestKey
{
public:
  explicit TestKey(std::uint8_t _number)
    : m_number(_number)
  {
    m_seed.fill(_number);
  }

  [[nodiscard]] Encoding::KeyGroup Group() const
  {
    return Made().group;
  }
  [[nodiscard]] Hash256 Name() const
  {
    return Made().name;
  }
  [[nodiscard]] Bytes Sign(const Hash256& _subject) const
  {
    Kept& made = Made();
    const auto [place, isNew] = made.signatures.try_emplace(_subject);
    if (isNew)
    {
      place->second.resize(made.key.SignatureBytes());
      static_cast<void>(made.key.Sign(_subject, place->second));
    }
    Encoding::Signature signature{.algorithm = static_cast<std::uint32_t>(made.key.Algorithm()), .bytes = place->second};
    return *Encoding::WriteSignatureRecord(
      {.subject = _subject, .groups = {{.keyGroup = made.name, .signatures = {std::move(signature)}}}});
  }
  [[nodiscard]] Encoding::SigningSecret Secret() const
  {
    return {static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), m_seed};
  }

private:
  /// What is kept of one number's key.
  struct Kept
  {
    explicit Kept(const std::array<std::uint8_t, Crypto::ED25519_SEED_BYTES>& _seed)
      : key(_seed)
    {
      const Crypto::PublicKeyView view = key.PublicKey();
      group = {.keys = {{.algorithm = static_cast<std::uint32_t>(view.algorithm), .bytes = Bytes(view.bytes.begin(), view.bytes.end())}}};
      name = *Encoding::NameOf(group);
    }

    Crypto::SigningKey key;
    Encoding::KeyGroup group;
    Hash256 name{};
    /// The signature over each hash this key has signed.
    std::map<Hash256, Bytes> signatures;
  };

  /// A suite's tests run one after another on one thread, so nothing guards this.
  [[nodiscard]] Kept& Made() const
  {
    static std::array<std::unique_ptr<Kept>, 256> g_made;
    std::unique_ptr<Kept>& made = g_made[m_number];
    if (made == nullptr)
    {
      made = std::make_unique<Kept>(m_seed);
    }
    return *made;
  }

public:
  /// Another key that goes with this one, for a test that needs a second key of the same owner.
  [[nodiscard]] TestKey Beside(std::uint8_t _by) const
  {
    return TestKey(static_cast<std::uint8_t>(m_number + _by));
  }

private:
  std::uint8_t m_number;
  std::array<std::uint8_t, Crypto::ED25519_SEED_BYTES> m_seed{};
};

[[nodiscard]] inline Hash256 Filled(std::uint8_t _byte)
{
  Hash256 hash{};
  hash.fill(_byte);
  return hash;
}

/// A list of one record. Braces would take the record for a list of its own bytes.
[[nodiscard]] inline std::vector<Bytes> Only(const Bytes& _record)
{
  return std::vector<Bytes>(1, _record);
}

/// What an optional holds. A test that finds nothing there fails.
template <class Optional> [[nodiscard]] auto& Held(Optional&& _optional)
{
  if (!_optional.has_value())
  {
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::Fail(L"there is nothing here");
  }
  return *_optional;
}

/// The results in an answer between two services, which are of this kind or the test fails.
template <class Result, class Answer> [[nodiscard]] const Result& ResultOf(const Answer& _answer)
{
  return std::get<Result>(Held(_answer.results));
}

[[nodiscard]] inline Principal DevicePrincipal(const Hash256& _device)
{
  return {.kind = PrincipalKind::Device, .name = _device};
}
[[nodiscard]] inline Principal ObjectPrincipal(const Hash256& _object)
{
  return {.kind = PrincipalKind::ActiveObject, .name = _object};
}

/// What a test may state otherwise about a token or a hosting decision.
struct Terms
{
  std::uint64_t issuedAtNanoseconds = WALL_START - HOUR;
  std::uint64_t expiresAtNanoseconds = WALL_START + 30 * DAY;
  std::vector<Encoding::Caveat> caveats = {};
  std::optional<Encoding::Delegation> authority = {};
  std::optional<Principal> issuer = {}; // where that is not the signing device
  std::optional<Hash256> approval = {}; // for a hosting decision on a node: the household's own unless this names one
  std::optional<Hash256> renewalOf = {};
  Encoding::GivenAfter after = {};
  bool isUnapproved = false; // it names none at all
};

class Household
{
public:
  struct Device
  {
    TestKey deviceKey{0};
    TestKey workingKey{0};
    Hash256 name{};
    Hash256 certificateName{};
    Credential certificate;

    [[nodiscard]] Encoding::SigningDevice Signer() const
    {
      return {.device = name, .certificate = certificateName};
    }
  };

  /// What a device's signing chain holds, for a store to answer with.
  struct Chain
  {
    std::vector<Encoding::LinkedItem> items;
    Encoding::ItemLink end;
    Bytes signatures; // over the end
  };

  Household()
    : Household(false)
  {
  }
  /// The edge is a node, unless a test needs three home devices.
  explicit Household(bool _isEdgeAtHome, bool _areSecurityKeysAccepted = true)
  {
    MakeEvents(_isEdgeAtHome, _areSecurityKeysAccepted);
    for (std::size_t index = 0; index < DEVICE_COUNT; ++index)
    {
      Certify(devices[index], WALL_START - DAY, WALL_START + 365 * DAY);
    }
    MakeObjects();
    released = Approved(task, Encoding::MarkNotSensitive{});
  }

  // ── Key events ──

  /// An event that a root key signs, as a device that holds every event of the household writes it (ADR-033). It is not
  /// added.
  [[nodiscard]] Encoding::SignedRecord RootEvent(const Encoding::KeyEventBody& _body, std::size_t _rootKey = 0) const
  {
    return RootSigned(author->WithLists({.restsOn = {}, .hadSeen = {}, .body = _body}, rootKeys[_rootKey].Name()), rootKeys[_rootKey]);
  }

  /// Adds an event that a root key signs, on top of all that there are.
  Hash256 AddRootEvent(const Encoding::KeyEventBody& _body, std::size_t _rootKey = 0)
  {
    return AddEvent(author->WithLists({.restsOn = {}, .hadSeen = {}, .body = _body}, rootKeys[_rootKey].Name()), rootKeys[_rootKey]);
  }

  /// Has the household's own view of its log take an event that was made apart from it, such as a suspension.
  void Show(const Encoding::SignedRecord& _event) const
  {
    static_cast<void>(author->TakeEvents({&_event, 1}));
  }

  /// A suspension, which is a link of its signer's chain.
  [[nodiscard]] Encoding::SignedRecord Suspension(std::size_t _signer, std::size_t _suspended, const Encoding::ItemLink& _cut) const
  {
    const Chain& chain = chains[_signer];
    const Encoding::ChainPlace place{.number = chain.end.number + 1, .previous = chain.end.hash};
    Bytes record =
      *Encoding::WriteKeyEvent({.restsOn = {},
                                .hadSeen = {},
                                .body = Encoding::SuspendDevice{
                                  .signer = devices[_signer].Signer(), .place = place, .device = devices[_suspended].name, .cut = _cut}});
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, record);
    Bytes signatures = devices[_signer].workingKey.Sign(Encoding::LinkOf(devices[_signer].name, place, Encoding::LinkKind::KeyEvent, name));
    return {.record = std::move(record), .signatures = std::move(signatures)};
  }

  [[nodiscard]] Encoding::SignedRecord RootSigned(const Encoding::KeyEvent& _event, const TestKey& _key) const
  {
    Bytes record = *Encoding::WriteKeyEvent(_event);
    Bytes signatures = _key.Sign(Crypto::HashOf(Crypto::HashKind::KeyEvent, record));
    return {.record = std::move(record), .signatures = std::move(signatures)};
  }

  // ── Credentials ──

  [[nodiscard]] static Credential Signed(Encoding::CredentialKind _kind, Bytes _item, const TestKey& _key)
  {
    Credential credential{.kind = _kind, .item = std::move(_item), .signatures = {}};
    credential.signatures = _key.Sign(Encoding::NameOf(credential));
    return credential;
  }

  void Certify(Device& _device, std::uint64_t _issuedAtNanoseconds, std::uint64_t _expiresAtNanoseconds) const
  {
    _device.certificate = Signed(Encoding::CredentialKind::WorkingKeyCertificate,
                                 *Encoding::WriteWorkingKeyCertificate({.device = _device.name,
                                                                        .position = position,
                                                                        .workingKeys = _device.workingKey.Group(),
                                                                        .issuedAtNanoseconds = _issuedAtNanoseconds,
                                                                        .expiresAtNanoseconds = _expiresAtNanoseconds}),
                                 _device.deviceKey);
    _device.certificateName = Encoding::NameOf(_device.certificate);
    static_cast<void>(author->TakeCertificate(_device.certificate.item, _device.certificate.signatures));
  }

  [[nodiscard]] Credential Token(std::size_t _signer, const Principal& _holder, const Hash256& _object, std::uint32_t _rights,
                                 const Terms& _terms = {}) const
  {
    const Device& signer = devices[_signer];
    return Signed(Encoding::CredentialKind::Token,
                  *Encoding::WriteToken({.issuer = _terms.issuer.value_or(DevicePrincipal(signer.name)),
                                         .signer = signer.Signer(),
                                         .authority = _terms.authority,
                                         .holder = _holder,
                                         .target = {.kind = Encoding::TargetKind::Object, .name = _object},
                                         .rights = _rights,
                                         .caveats = _terms.caveats,
                                         .issuedAtNanoseconds = _terms.issuedAtNanoseconds,
                                         .expiresAtNanoseconds = _terms.expiresAtNanoseconds}),
                  signer.workingKey);
  }

  [[nodiscard]] Credential Hosting(std::size_t _signer, const Hash256& _object, std::size_t _host, const Hash256& _task,
                                   const Terms& _terms = {}) const
  {
    const Device& signer = devices[_signer];
    std::optional<Hash256> approval = _terms.approval;
    if (const Encoding::AddDevice* host = author->FindDevice(devices[_host].name);
        host != nullptr && host->role == Encoding::DeviceRole::Node && !approval && !_terms.isUnapproved)
    {
      approval = Encoding::NameOf(released);
    }
    return Signed(Encoding::CredentialKind::HostingDecision,
                  *Encoding::WriteHostingDecision({.object = _object,
                                                   .host = devices[_host].name,
                                                   .task = _task,
                                                   .signer = signer.Signer(),
                                                   .position = position,
                                                   .issuedAtNanoseconds = _terms.issuedAtNanoseconds,
                                                   .expiresAtNanoseconds = _terms.expiresAtNanoseconds,
                                                   .after = _terms.after,
                                                   .approval = approval,
                                                   .renewalOf = _terms.renewalOf}),
                  signer.workingKey);
  }

  /// A delegation to an agent, which lasts as long as one may unless the terms say less.
  [[nodiscard]] Credential Delegated(std::size_t _signer, const Hash256& _agent, const Hash256& _task, const Encoding::AgentScope& _scope,
                                     std::uint64_t _issuedAtNanoseconds = WALL_START - HOUR, std::uint64_t _lifetimeNanoseconds = DAY) const
  {
    const Device& signer = devices[_signer];
    return Signed(Encoding::CredentialKind::AgentDelegation,
                  *Encoding::WriteAgentDelegation(
                    {.agent = _agent,
                     .task = _task,
                     .scope = _scope,
                     .signer = signer.Signer(),
                     .position = position,
                     .issuedAtNanoseconds = _issuedAtNanoseconds,
                     .expiresAtNanoseconds = std::min(_issuedAtNanoseconds + _lifetimeNanoseconds, _scope.untilNanoseconds),
                     .after = {}}),
                  signer.workingKey);
  }

  /// An approval with both its signatures: by a root key, and by the device that says it decides the task.
  [[nodiscard]] Credential Approved(const Hash256& _task, const Encoding::ApprovalBody& _body, std::size_t _rootKey = 0,
                                    std::size_t _signer = CENTER, std::uint64_t _issuedAtNanoseconds = WALL_START - HOUR,
                                    const Encoding::GivenAfter& _after = {}) const
  {
    const Device& signer = devices[_signer];
    Credential credential{.kind = Encoding::CredentialKind::Approval,
                          .item = *Encoding::WriteApproval({.task = _task,
                                                            .approvedBy = rootKeys[_rootKey].Name(),
                                                            .signer = signer.Signer(),
                                                            .position = position,
                                                            .issuedAtNanoseconds = _issuedAtNanoseconds,
                                                            .after = _after,
                                                            .body = _body}),
                          .signatures = {}};
    credential.signatures = SignedByBoth(Encoding::NameOf(credential), rootKeys[_rootKey], signer.workingKey);
    return credential;
  }
  [[nodiscard]] static Bytes SignedByBoth(const Hash256& _subject, const TestKey& _one, const TestKey& _other)
  {
    Encoding::SignatureRecord record = *Encoding::ReadSignatureRecord(_one.Sign(_subject));
    record.groups.push_back(std::move(Encoding::ReadSignatureRecord(_other.Sign(_subject))->groups.front()));
    std::ranges::sort(record.groups, {}, &Encoding::GroupSignature::keyGroup);
    return *Encoding::WriteSignatureRecord(record);
  }

  /// The salt tells two apart that say the same.
  [[nodiscard]] Credential Withdrawn(std::size_t _signer, const Encoding::WithdrawnMatter& _matter, std::vector<Hash256> _replaces = {},
                                     std::uint8_t _salt = 1) const
  {
    const Device& signer = devices[_signer];
    Hash256 salt{};
    salt[0] = _salt;
    std::ranges::sort(_replaces);
    return Signed(
      Encoding::CredentialKind::Withdrawal,
      *Encoding::WriteApprovalWithdrawal({.signer = signer.Signer(), .salt = salt, .matter = _matter, .replaces = std::move(_replaces)}),
      signer.workingKey);
  }

  [[nodiscard]] static Encoding::Credentials Together(std::vector<Credential> _items)
  {
    std::ranges::sort(_items,
                      [](const Credential& _one, const Credential& _other) { return Encoding::NameOf(_one) < Encoding::NameOf(_other); });
    return {.items = std::move(_items)};
  }

  // ── Objects ──

  /// Creates an object as the center's next link.
  Hash256 Create(const Encoding::CreateObject& _creation)
  {
    Bytes change = *Encoding::WriteChange({.signer = devices[CENTER].Signer(),
                                           .place = {.number = chains[CENTER].end.number + 1, .previous = chains[CENTER].end.hash},
                                           .position = position,
                                           .delegation = {},
                                           .intent = {},
                                           .body = _creation});
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, change);
    creations.emplace_back(name, std::move(change));
    Extend(CENTER, name, Encoding::LinkKind::Change);
    return name;
  }

  /// Objects of the task, more than one check has rounds in which to ask the store for a creation.
  std::vector<Hash256> CreateMany(std::size_t _count)
  {
    std::vector<Hash256> objects;
    objects.reserve(_count);
    for (std::size_t index = 0; index < _count; ++index)
    {
      objects.push_back(Create({.mode = Encoding::MergeMode{}, .objectType = 2, .owningTask = task, .binding = {}}));
    }
    return objects;
  }

  /// Puts an item on a device's chain, signed. What it is has to be said, since it is in the link.
  void Extend(std::size_t _device, const Hash256& _item, Encoding::LinkKind _kind)
  {
    Chain& chain = chains[_device];
    const Encoding::ChainPlace place{.number = chain.end.number + 1, .previous = chain.end.hash};
    chain.items.push_back({.kind = _kind, .name = _item});
    chain.end = {.number = place.number, .hash = Encoding::LinkOf(devices[_device].name, place, _kind, _item)};
    chain.signatures = devices[_device].workingKey.Sign(chain.end.hash);
  }

  [[nodiscard]] Encoding::DeviceKeys KeysOf(std::size_t _device) const
  {
    const Device& device = devices[_device];
    return {.sealing = Encoding::KeySealing::Open,
            .identity = identity,
            .device = device.name,
            .certificate = device.certificateName,
            .deviceKeys = {device.deviceKey.Secret()},
            .workingKeys = {device.workingKey.Secret()},
            .unwrappingKeys = {Encoding::SigningSecret(WRAPPING, UnwrappingSeed(UnwrappingNumber(_device)))}};
  }

  /// What an unwrapping key of the tests is made from, by a number: 4 is the recovery key's, and 30 and up the devices'.
  [[nodiscard]] static std::array<std::uint8_t, Crypto::XWING_SEED_BYTES> UnwrappingSeed(std::uint8_t _number)
  {
    std::array<std::uint8_t, Crypto::XWING_SEED_BYTES> seed{};
    seed.fill(_number);
    return seed;
  }
  static constexpr std::uint8_t RECOVERY_KEY = 4;
  static constexpr std::uint32_t WRAPPING = 257;
  [[nodiscard]] static Encoding::KeyGroup Wrapping(std::uint8_t _number)
  {
    // Worked out once in a run of the suite, as a TestKey is: the same seed is always the same key.
    static std::array<std::optional<Encoding::KeyGroup>, 256> g_made;
    std::optional<Encoding::KeyGroup>& made = g_made[_number];
    if (!made.has_value())
    {
      const Crypto::XWingPrivateKey key(UnwrappingSeed(_number));
      const auto publicKey = key.PublicKey();
      made = Encoding::KeyGroup{.keys = {{.algorithm = WRAPPING, .bytes = Bytes(publicKey.begin(), publicKey.end())}}};
    }
    return *made;
  }
  [[nodiscard]] static std::uint8_t UnwrappingNumber(std::size_t _device)
  {
    return static_cast<std::uint8_t>(30 + _device);
  }
  /// The name of the group a device unwraps with, as a wrap names its reader.
  [[nodiscard]] static Hash256 UnwrappingGroup(std::size_t _device)
  {
    return *Encoding::NameOf(Wrapping(UnwrappingNumber(_device)));
  }

  std::array<TestKey, 2> rootKeys{TestKey(1), TestKey(2)};
  TestKey strangeKey{99};
  Hash256 identity{};
  std::vector<Encoding::SignedRecord> events;
  /// What an item of a device cites. A device that is no heir and that resumes after no lift has nothing to name.
  Encoding::LogPosition position;
  /// The log as a device that holds every event of the household judges it, by which the next event is written.
  std::shared_ptr<BrokerCore::KeyLog> author;
  std::array<Device, DEVICE_COUNT> devices;
  std::array<Chain, DEVICE_COUNT> chains;
  std::vector<std::pair<Hash256, Bytes>> creations;

  Hash256 task{};      // decided by the center
  Hash256 counter{};   // an active object of the task that merges
  Hash256 ledger{};    // an active object of the task that the center decides
  Hash256 starter{};   // an active object of the task that calls the others
  Hash256 otherTask{}; // decided by the center too
  Hash256 stranger{};  // an object of the other task
  Credential released; // marks the task not sensitive

private:
  void MakeEvents(bool _isEdgeAtHome, bool _areSecurityKeysAccepted)
  {
    std::vector<Encoding::KeyGroup> groups{rootKeys[0].Group(), rootKeys[1].Group()};
    std::ranges::sort(groups, {}, [](const Encoding::KeyGroup& _group) { return *Encoding::NameOf(_group); });
    std::vector<std::uint32_t> signing{static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519)};
    if (_areSecurityKeysAccepted)
    {
      signing.push_back(static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SecurityKeyP256));
    }
    const Encoding::KeyEvent inception{.restsOn = {},
                                       .hadSeen = {},
                                       .body = Encoding::Inception{.rootKeys = std::move(groups),
                                                                   .fallbackCommitment = TestKey(3).Name(),
                                                                   .recoveryKey = Wrapping(RECOVERY_KEY),
                                                                   .algorithms = {.signing = signing, .wrapping = {WRAPPING}}}};
    author = std::make_shared<BrokerCore::KeyLog>(Crypto::HashOf(Crypto::HashKind::KeyEvent, *Encoding::WriteKeyEvent(inception)));
    identity = AddEvent(inception, rootKeys[0]);
    for (std::size_t index = 0; index < DEVICE_COUNT; ++index)
    {
      const auto number = static_cast<std::uint8_t>(index);
      Device& device = devices[index];
      device.deviceKey = TestKey(static_cast<std::uint8_t>(10 + number));
      device.workingKey = TestKey(static_cast<std::uint8_t>(20 + number));
      Encoding::AddDevice added{.role = index == EDGE && !_isEdgeAtHome ? Encoding::DeviceRole::Node : Encoding::DeviceRole::Home,
                                .nodePlace = {},
                                .isInteractive = index != EDGE || _isEdgeAtHome, // a suspension takes one that is
                                .signingKeys = device.deviceKey.Group(),
                                .unwrappingKeys = Wrapping(UnwrappingNumber(index))};
      if (index == EDGE && !_isEdgeAtHome)
      {
        added.nodePlace = Encoding::NodePlace::OnPremises;
      }
      device.name = AddRootEvent(added);
    }
  }

  void MakeObjects()
  {
    const Encoding::ActiveBinding binding{.app = Filled(0x50), .component = Filled(0x51), .exportedInterface = Filled(0x52)};
    const Encoding::DecidedByOneDevice byCenter{devices[CENTER].name};
    task = Create({.mode = byCenter, .objectType = Encoding::TASK_OBJECT_TYPE, .owningTask = {}, .binding = {}});
    counter = Create({.mode = Encoding::MergeMode{}, .objectType = 2, .owningTask = task, .binding = binding});
    ledger = Create({.mode = byCenter, .objectType = 3, .owningTask = task, .binding = binding});
    starter = Create({.mode = Encoding::MergeMode{}, .objectType = 6, .owningTask = task, .binding = binding});
    otherTask = Create({.mode = byCenter, .objectType = 5, .owningTask = {}, .binding = {}});
    stranger = Create({.mode = Encoding::MergeMode{}, .objectType = 2, .owningTask = otherTask, .binding = binding});
  }

  Hash256 AddEvent(const Encoding::KeyEvent& _event, const TestKey& _key)
  {
    events.push_back(RootSigned(_event, _key));
    Show(events.back());
    return Crypto::HashOf(Crypto::HashKind::KeyEvent, events.back().record);
  }
};

/// A household whose laptop is a second node.
[[nodiscard]] inline Household WithNode(Encoding::NodePlace _place)
{
  Household house;
  Household::Device node;
  node.deviceKey = TestKey(60);
  node.workingKey = TestKey(61);
  node.name = house.AddRootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Node,
                                                     .nodePlace = _place,
                                                     .isInteractive = false,
                                                     .signingKeys = node.deviceKey.Group(),
                                                     .unwrappingKeys = Household::Wrapping(62)});
  house.Certify(node, WALL_START - DAY, WALL_START + 365 * DAY);
  house.devices[LAPTOP] = std::move(node);
  house.chains[LAPTOP] = {};
  return house;
}

} // namespace Neuron::BrokerCoreTests
