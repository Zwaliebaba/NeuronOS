// BrokerCore/SecurityKeyDesk.cpp
#include "pch.h"

#include "BrokerCore/SecurityKeyDesk.h"

#include "BrokerCore/PreparedRecords.h"
#include "BrokerCore/ServingParts.h"
#include "Crypto/SecurityKeySignature.h"
#include "Crypto/Signature.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::RootKeyStage;
using Encoding::RootKeyTrouble;
using PCode::Outcome;

constexpr auto SECURITY_KEY_ALGORITHM = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SecurityKeyP256);

[[nodiscard]] bool IsSecurityKey(const Encoding::KeyGroup& _keys) noexcept
{
  return _keys.keys.size() == 1 && _keys.keys[0].algorithm == SECURITY_KEY_ALGORITHM &&
         _keys.keys[0].bytes.size() == Crypto::SECURITY_KEY_PUBLIC_KEY_BYTES;
}

/// The group's one public key as a credential, whose ID isn't known.
[[nodiscard]] SecurityKeyCredential WithoutId(const Encoding::KeyGroup& _securityKey) noexcept
{
  SecurityKeyCredential credential;
  std::ranges::copy(_securityKey.keys[0].bytes, credential.publicKey.begin());
  return credential;
}

[[nodiscard]] SecurityKeyCredential FromKept(const Encoding::KeptCredential& _kept) noexcept
{
  SecurityKeyCredential credential{.id = _kept.id, .publicKey = {}};
  std::ranges::copy(_kept.publicKey, credential.publicKey.begin()); // whose size the reader checked
  return credential;
}

[[nodiscard]] std::optional<SecurityKeyCredential> FromKept(const std::optional<Encoding::KeptCredential>& _kept) noexcept
{
  return _kept ? std::optional(FromKept(*_kept)) : std::nullopt;
}

[[nodiscard]] Encoding::KeptCredential ToKept(const SecurityKeyCredential& _credential) noexcept
{
  return {.id = _credential.id, .publicKey = {_credential.publicKey.begin(), _credential.publicKey.end()}};
}

[[nodiscard]] bool IsOf(const Encoding::KeptRootKey& _kept, const Encoding::KeyGroup& _rootKey) noexcept
{
  return IsSecurityKey(_rootKey) && _kept.signing.publicKey == _rootKey.keys[0].bytes;
}

[[nodiscard]] Crypto::Hash256 NameOfGroup(const Encoding::KeyGroup& _keys) noexcept
{
  return Encoding::NameOf(_keys).value_or(Crypto::Hash256{});
}

[[nodiscard]] RootKeyTrouble TroubleOf(SecurityKeyFault _fault) noexcept
{
  switch (_fault)
  {
  case SecurityKeyFault::GivenUp:
    return RootKeyTrouble::NotAnswered;
  case SecurityKeyFault::AlreadyHeld:
    return RootKeyTrouble::AlreadyYours;
  case SecurityKeyFault::NotASecurityKey:
    return RootKeyTrouble::NotUsable;
  case SecurityKeyFault::WindowsTooOld:
    return RootKeyTrouble::WindowsTooOld;
  case SecurityKeyFault::Refused:
    return RootKeyTrouble::Refused;
  case SecurityKeyFault::NotAnAnswer:
    return RootKeyTrouble::NotRight;
  case SecurityKeyFault::NoScreen:
    return RootKeyTrouble::NoScreen;
  case SecurityKeyFault::TooSoon:
    return RootKeyTrouble::TooSoon;
  case SecurityKeyFault::NotAsked:
    break;
  case SecurityKeyFault::KeyFull:
    return RootKeyTrouble::KeyFull;
  }
  return RootKeyTrouble::NotAsked;
}

[[nodiscard]] Encoding::OwnerAnswer Refused(Outcome _outcome, std::uint32_t _detail) noexcept
{
  return {.outcome = _outcome, .detail = _detail, .body = {}};
}

[[nodiscard]] Encoding::OwnerAnswer Done(const Encoding::RootKeyResult& _result) noexcept
{
  auto body = Encoding::WriteRootKeyResult(_result);
  return body ? Encoding::OwnerAnswer{.outcome = Outcome::Done, .detail = 0, .body = std::move(*body)}
              : Refused(Outcome::NeedsChecking, DetailOf(PCode::Detail::ResultTooLarge));
}

} // namespace

SecurityKeyDesk::SecurityKeyDesk(Platform::Port& _port, SecurityKeyAsker& _asker, Host&& _host) noexcept
  : m_asker(_asker),
    m_host(std::move(_host)),
    m_maker(_port, {.ask = [this](SecurityKeyQuestion&& _question, SecurityKeyAsker::OnResult&& _onResult)
                    { return m_asker.Ask(std::move(_question), std::move(_onResult)); },
                    .giveUp = [this] { m_asker.GiveUp(); },
                    .onStep = [this](const RootKeyStep& _step) { OnStep(_step); },
                    .onLearned =
                      [this](const Crypto::Hash256& _rootKey, const std::vector<std::uint8_t>& _id)
                    {
                      for (const RootKey& rootKey : SecurityKeys())
                      {
                        if (NameOfGroup(rootKey.keys) == _rootKey)
                        {
                          Learn(rootKey.keys, _id);
                        }
                      }
                    },
                    .onEnd = [this](RootKeyMaker::Result&& _result) { OnMade(std::move(_result)); }})
{
}

SecurityKeyDesk::~SecurityKeyDesk()
{
  EndWhatIsUnderWay(false); // what the asker holds of this desk ends with it, and nothing is kept any more
}

void SecurityKeyDesk::Start() noexcept
{
  if (!m_host.read)
  {
    m_isRead = true;
    return;
  }
  m_host.read(
    [this, alive = std::weak_ptr<bool>(m_alive)](bool _hasStoreSaid, std::optional<std::vector<std::uint8_t>>&& _bytes)
    {
      if (alive.expired())
      {
        return;
      }
      // A book that doesn't read may be a newer NeuronCore's, and one that the store was silent about may be there. Neither is
      // an empty one: the IDs in it are nowhere else. It is left as it is, and every root key still signs, after its PIN.
      if (_hasStoreSaid && !_bytes)
      {
        m_isBookOurs = true;
      }
      else if (auto book = _hasStoreSaid ? Encoding::ReadRootKeyBook(*_bytes)
                                         : std::expected<Encoding::RootKeyBook, Encoding::EncodingFault>(
                                             std::unexpected(Encoding::EncodingFault::Truncated)))
      {
        m_book = std::move(*book);
        m_isBookOurs = true;
      }
      m_isRead = true;
    });
}

void SecurityKeyDesk::Serve(std::span<const std::uint8_t> _body, const OnAnswer& _onAnswer) noexcept
{
  const auto request = Encoding::ReadRootKeyRequest(_body);
  if (!request)
  {
    _onAnswer(request.error() == Encoding::EncodingFault::UnsupportedVersion
                ? Refused(Outcome::UnsupportedVersion, 0)
                : Refused(Outcome::Rejected, DetailOf(PCode::Detail::BadValue)));
    return;
  }
  if (std::holds_alternative<Encoding::AskRootKeysHere>(*request))
  {
    Encoding::RootKeysHere here;
    for (const RootKey& rootKey : SecurityKeys())
    {
      if (rootKey.isStanding && here.rootKeys.size() < Encoding::ROOT_KEYS_HERE_MAX)
      {
        here.rootKeys.push_back(NameOfGroup(rootKey.keys));
      }
    }
    std::ranges::sort(here.rootKeys);
    _onAnswer(Done(here));
    return;
  }
  if (const auto* const goOn = std::get_if<Encoding::AskGoOnWithRootKey>(&*request))
  {
    if (ProgressOf(goOn->number).stage == RootKeyStage::SwapKeys)
    {
      m_maker.GoOn();
    }
    _onAnswer(Done(ProgressOf(goOn->number)));
    return;
  }
  if (const auto* const givenUp = std::get_if<Encoding::AskGiveUpRootKey>(&*request))
  {
    if (m_progress && m_progress->number == givenUp->number)
    {
      EndWhatIsUnderWay();
    }
    _onAnswer(Done(ProgressOf(givenUp->number)));
    return;
  }
  if (const auto* const asked = std::get_if<Encoding::AskRootKeyProgress>(&*request))
  {
    _onAnswer(Done(ProgressOf(asked->number)));
    return;
  }

  if (!m_isRead)
  {
    _onAnswer(Refused(Outcome::Busy, 0));
    return;
  }
  // The same number again changes nothing, whatever came of it.
  if (const auto* const make = std::get_if<Encoding::AskMakeRootKey>(&*request))
  {
    if (!m_host.keep)
    {
      _onAnswer(Refused(Outcome::Rejected, DetailOf(Encoding::ServiceDetail::NoIdentity)));
      return;
    }
    if (ProgressOf(make->number).stage == RootKeyStage::Nothing)
    {
      Make(*make);
    }
    _onAnswer(Done(ProgressOf(make->number)));
  }
  else if (const auto* const sign = std::get_if<Encoding::AskSignWithRootKey>(&*request))
  {
    if (ProgressOf(sign->number).stage == RootKeyStage::Nothing)
    {
      Sign(*sign);
    }
    _onAnswer(Done(ProgressOf(sign->number)));
  }
}

bool SecurityKeyDesk::IsMadeHere(const Encoding::KeyGroup& _rootKey) const noexcept
{
  return HasMade(_rootKey) && std::ranges::none_of(SecurityKeys(), [&_rootKey](const RootKey& _known) { return _known.keys == _rootKey; });
}

bool SecurityKeyDesk::HasMade(const Encoding::KeyGroup& _rootKey) const noexcept
{
  const Encoding::KeptRootKey* const kept = FindKept(_rootKey);
  return kept != nullptr && kept->recovery && kept->unlocking;
}

std::vector<SecurityKeyDesk::RootKey> SecurityKeyDesk::SecurityKeys() const noexcept
{
  std::vector<RootKey> found = m_host.rootKeys();
  std::erase_if(found, [](const RootKey& _rootKey) { return !IsSecurityKey(_rootKey.keys); });
  return found;
}

// ── One at a time ──

void SecurityKeyDesk::Begin(std::uint64_t _number) noexcept
{
  EndWhatIsUnderWay();
  m_progress = Progress{.number = _number, .stage = RootKeyStage::Touch, .rootKey = {}, .step = 1, .stepCount = 1};
}

void SecurityKeyDesk::EndWhatIsUnderWay(bool _mayKeep) noexcept
{
  // Forgotten first, so that nothing is said of what ends now.
  m_progress.reset();
  const std::optional<Encoding::KeyGroup> named = std::exchange(m_namedInAsk, std::nullopt);
  if (std::exchange(m_isSigning, false))
  {
    m_asker.GiveUp();
    // A key that stays silent at a false ID is given up on the page, each time. So an ID that nothing proved goes here too.
    if (named && _mayKeep)
    {
      ForgetLearned(*named);
    }
  }
  m_maker.GiveUp();
}

void SecurityKeyDesk::Make(const Encoding::AskMakeRootKey& _asked) noexcept
{
  Begin(_asked.number);
  if (!m_host.couldSecurityKeysBeAccepted())
  {
    Fail(RootKeyTrouble::NotAccepted);
    return;
  }
  // Its credentials could not be kept, so it is said before the first touch and not after the sixth.
  if (!m_isBookOurs)
  {
    Fail(RootKeyTrouble::NotKept);
    return;
  }
  std::vector<KnownRootKey> known;
  for (const RootKey& rootKey : SecurityKeys())
  {
    const Encoding::KeptRootKey* const kept = FindKept(rootKey.keys);
    // An ID that came with an answer is proven once an ask that named it was signed. Until then a key that stands is asked
    // first: a false ID would let the security key that is in become a second root key, and nobody told. The ID is handed
    // over all the same, since a true one keeps its key out where nobody is asked first.
    const bool isIdProven = kept == nullptr || kept->recovery || kept->unlocking || std::ranges::contains(m_proven, rootKey.keys);
    known.push_back({.name = NameOfGroup(rootKey.keys),
                     .isStanding = rootKey.isStanding,
                     .signing = kept != nullptr ? FromKept(kept->signing) : WithoutId(rootKey.keys),
                     .isIdProven = isIdProven,
                     .recovery = kept != nullptr ? FromKept(kept->recovery) : std::nullopt,
                     .unlocking = kept != nullptr ? FromKept(kept->unlocking) : std::nullopt});
  }
  if (!m_maker.Make(std::move(known), _asked.isUnsureAllowed))
  {
    Fail(RootKeyTrouble::NotAsked);
  }
}

void SecurityKeyDesk::Sign(const Encoding::AskSignWithRootKey& _asked) noexcept
{
  Begin(_asked.number);
  std::vector<RootKey> rootKeys = SecurityKeys();
  // A key event is prepared for a root key that stands, and a switch also for the root key of its past, which may stand no
  // more, and for those that it names, of which one may be made here and in no log so far (ADR-078). A key that doesn't
  // stand signs a switch and nothing else: an event that was prepared for it while it stood is still noted, and signed now
  // it would contest the identity.
  const auto event = _asked.kind == Encoding::RootKeySigns::KeyEvent
                       ? Encoding::ReadKeyEvent(_asked.record)
                       : std::expected<Encoding::KeyEvent, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
  const bool isSwitch = event && std::holds_alternative<Encoding::SwitchRootKeys>(event->body);
  if (isSwitch)
  {
    for (const Encoding::KeptRootKey& kept : m_book.keys)
    {
      if (Encoding::KeyGroup made = GroupOf(FromKept(kept.signing)); IsMadeHere(made))
      {
        rootKeys.push_back({.keys = std::move(made), .isStanding = false});
      }
    }
  }
  const auto found = std::ranges::find_if(rootKeys, [&_asked, isSwitch](const RootKey& _rootKey)
                                          { return (_rootKey.isStanding || isSwitch) && NameOfGroup(_rootKey.keys) == _asked.rootKey; });
  if (found == rootKeys.end() || !m_host.isPrepared(_asked.kind, _asked.rootKey, _asked.record))
  {
    Fail(RootKeyTrouble::NotPrepared);
    return;
  }
  const Encoding::KeptRootKey* const kept = FindKept(found->keys);
  const Crypto::Hash256 subject = NameToSign(_asked.kind, _asked.record);
  std::vector<Encoding::KeyGroup> asked{found->keys};
  // Everything but an approval takes the PIN (ADR-041).
  SecurityKeyQuestion question =
    AskToSign(kept != nullptr ? FromKept(kept->signing) : WithoutId(found->keys), subject, _asked.kind != Encoding::RootKeySigns::Approval);
  // Whoever lost everything holds one of the root keys and can't say which, and any of them may permit the reading. No ID is
  // known then, so the one that the signature fits is taken.
  const bool isForAny = _asked.kind == Encoding::RootKeySigns::BackupPermit && kept == nullptr;
  if (isForAny)
  {
    for (const RootKey& rootKey : rootKeys)
    {
      if (rootKey.isStanding && rootKey.keys != found->keys && FindKept(rootKey.keys) == nullptr)
      {
        question.credentials.push_back(WithoutId(rootKey.keys));
        asked.push_back(rootKey.keys);
      }
    }
  }
  m_isSigning = m_asker.Ask(std::move(question), [this, asked = std::move(asked), subject, hasNoId = kept == nullptr](
                                                   SecurityKeyResult&& _result) { OnSigned(asked, subject, hasNoId, std::move(_result)); });
  if (!m_isSigning)
  {
    Fail(RootKeyTrouble::NotAsked);
    return;
  }
  m_namedInAsk = kept != nullptr ? std::optional(found->keys) : std::nullopt;
  m_progress = Progress{.number = _asked.number,
                        .stage = RootKeyStage::Touch,
                        .rootKey = isForAny ? std::nullopt : std::optional(_asked.rootKey),
                        .step = 1,
                        .stepCount = 1};
}

void SecurityKeyDesk::OnStep(const RootKeyStep& _step) noexcept
{
  if (m_progress)
  {
    m_progress->stage = _step.isSwap ? RootKeyStage::SwapKeys : RootKeyStage::Touch;
    m_progress->rootKey = _step.rootKey;
    m_progress->step = _step.step;
    m_progress->stepCount = _step.stepCount;
    m_progress->mayLeaveEntry = _step.mayLeaveEntry;
  }
}

void SecurityKeyDesk::OnMade(RootKeyMaker::Result&& _result) noexcept
{
  if (!m_progress)
  {
    return;
  }
  if (!_result)
  {
    Fail(TroubleOf(_result.error().fault), _result.error().isOtherUnknown, _result.error().mayLeaveEntry);
    return;
  }
  const std::uint64_t number = m_progress->number;
  // Kept first, and told then: whoever is told may have it added to the log at once.
  Encoding::KeyGroup made = GroupOf(_result->signing);
  PutKept({.signing = ToKept(_result->signing), .recovery = ToKept(_result->recovery), .unlocking = ToKept(_result->unlocking)});
  KeepBook(
    [this, made = std::move(made), number](bool _isKept)
    {
      if (!m_progress || m_progress->number != number)
      {
        return;
      }
      if (!_isKept)
      {
        std::erase_if(m_book.keys, [&made](const Encoding::KeptRootKey& _kept) { return IsOf(_kept, made); });
        Fail(RootKeyTrouble::NotKept, false, true);
        return;
      }
      m_progress = Progress{.number = number, .stage = RootKeyStage::Done, .made = made};
    });
}

void SecurityKeyDesk::OnSigned(const std::vector<Encoding::KeyGroup>& _asked, const Crypto::Hash256& _subject, bool _hasNoId,
                               SecurityKeyResult&& _result) noexcept
{
  m_isSigning = false;
  m_namedInAsk.reset();
  if (!m_progress)
  {
    return;
  }
  const std::uint64_t number = m_progress->number;
  auto* const answered = _result ? std::get_if<SignedBySecurityKey>(&*_result) : nullptr;
  if (answered == nullptr)
  {
    // Without an ID any security key that holds a root key may answer, also one of somebody else's or one that was replaced.
    const bool isOther = !_result && _result.error() == SecurityKeyFault::NotAnAnswer && _hasNoId;
    // Whoever had the asking process once could put a false ID beside a true signature. The key refuses every ask that names
    // it, so it goes, and the next ask is without an ID and with the PIN.
    if (!_hasNoId && (_result || _result.error() == SecurityKeyFault::Refused || _result.error() == SecurityKeyFault::GivenUp ||
                      _result.error() == SecurityKeyFault::NotAnAnswer))
    {
      ForgetLearned(_asked.front());
    }
    Fail(isOther ? RootKeyTrouble::OtherKey : _result ? RootKeyTrouble::NotRight : TroubleOf(_result.error()));
    return;
  }
  const Encoding::KeyGroup& keys = _asked[answered->credential];
  if (!_hasNoId && !std::ranges::contains(m_proven, keys))
  {
    m_proven.push_back(keys); // the key signed at an ask that named this ID, so it is the key's
  }
  if (!answered->id.empty())
  {
    Learn(keys, answered->id);
  }
  auto signatures = Encoding::WriteSignatureRecord(
    {.subject = _subject,
     .groups = {
       {.keyGroup = NameOfGroup(keys), .signatures = {{.algorithm = SECURITY_KEY_ALGORITHM, .bytes = std::move(answered->signature)}}}}});
  if (!signatures)
  {
    Fail(RootKeyTrouble::NotRight);
    return;
  }
  m_progress = Progress{.number = number, .stage = RootKeyStage::Done, .signatures = std::move(*signatures)};
}

void SecurityKeyDesk::Fail(RootKeyTrouble _trouble, bool _isOtherUnknown, bool _mayLeaveEntry) noexcept
{
  if (m_progress)
  {
    m_progress = Progress{.number = m_progress->number,
                          .stage = RootKeyStage::Failed,
                          .trouble = _trouble,
                          .isOtherUnknown = _isOtherUnknown,
                          .mayLeaveEntry = _mayLeaveEntry};
  }
}

SecurityKeyDesk::Progress SecurityKeyDesk::ProgressOf(std::uint64_t _number) const noexcept
{
  return m_progress && m_progress->number == _number ? *m_progress : Progress{.number = _number};
}

// ── The book ──

const Encoding::KeptRootKey* SecurityKeyDesk::FindKept(const Encoding::KeyGroup& _rootKey) const noexcept
{
  const auto found = std::ranges::find_if(m_book.keys, [&_rootKey](const Encoding::KeptRootKey& _kept) { return IsOf(_kept, _rootKey); });
  return found == m_book.keys.end() ? nullptr : &*found;
}

void SecurityKeyDesk::Learn(const Encoding::KeyGroup& _rootKey, const std::vector<std::uint8_t>& _id) noexcept
{
  // A machine without an identity knows its root keys from storage nodes alone, and keeps nothing on their word.
  // An ID that was learned gives way to one that is learned anew. The IDs of a key that was made here stay.
  const Encoding::KeptRootKey* const kept = FindKept(_rootKey);
  if (!m_host.keep || !m_isBookOurs || (kept != nullptr && (kept->recovery || kept->unlocking || kept->signing.id == _id)))
  {
    return;
  }
  std::erase(m_proven, _rootKey);
  PutKept({.signing = {.id = _id, .publicKey = _rootKey.keys[0].bytes}});
  KeepBook([](bool) {}); // where the store didn't, it is learned again
}

void SecurityKeyDesk::ForgetLearned(const Encoding::KeyGroup& _rootKey) noexcept
{
  const Encoding::KeptRootKey* const kept = FindKept(_rootKey);
  if (kept == nullptr || kept->recovery || kept->unlocking || !m_host.keep || !m_isBookOurs)
  {
    return;
  }
  std::erase_if(m_book.keys, [&_rootKey](const Encoding::KeptRootKey& _kept) { return IsOf(_kept, _rootKey); });
  std::erase(m_proven, _rootKey);
  KeepBook([](bool) {}); // where the store didn't, the next ask that names it fails and forgets it again
}

void SecurityKeyDesk::PutKept(Encoding::KeptRootKey&& _rootKey) noexcept
{
  std::vector<Encoding::KeptRootKey>& keys = m_book.keys;
  std::erase_if(keys, [&_rootKey](const Encoding::KeptRootKey& _kept) { return _kept.signing.publicKey == _rootKey.signing.publicKey; });
  keys.push_back(std::move(_rootKey));

  const std::vector<RootKey> named = SecurityKeys();
  const auto placeOf = [&named](const Encoding::KeptRootKey& _kept)
  { return std::ranges::find_if(named, [&_kept](const RootKey& _known) { return IsOf(_kept, _known.keys); }); };
  const auto isUnused = [&](const Encoding::KeptRootKey& _kept) { return placeOf(_kept) == named.end(); };
  const auto isStanding = [&](const Encoding::KeptRootKey& _kept) { return !isUnused(_kept) && placeOf(_kept)->isStanding; };
  if (std::ranges::count_if(keys, isUnused) > static_cast<std::ptrdiff_t>(UNUSED_ROOT_KEYS_MAX))
  {
    keys.erase(std::ranges::find_if(keys, isUnused));
  }
  if (keys.size() > Encoding::ROOT_KEY_BOOK_KEYS_MAX)
  {
    // At most eight stand and four are unused, so there is one that was replaced. The oldest goes first.
    const auto replaced =
      std::ranges::find_if(keys, [&](const Encoding::KeptRootKey& _kept) { return !isUnused(_kept) && !isStanding(_kept); });
    keys.erase(replaced != keys.end() ? replaced : keys.begin());
  }
}

void SecurityKeyDesk::KeepBook(std::function<void(bool)>&& _onKept) noexcept
{
  auto bytes = Encoding::WriteRootKeyBook(m_book);
  if (!bytes)
  {
    _onKept(false);
    return;
  }
  m_host.keep(std::move(*bytes),
              [alive = std::weak_ptr<bool>(m_alive), onKept = std::move(_onKept)](bool _isKept)
              {
                if (!alive.expired())
                {
                  onKept(_isKept);
                }
              });
}

} // namespace Neuron::BrokerCore
