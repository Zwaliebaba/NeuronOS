// BrokerCore/RootKeyMaker.h
//
// Makes a root key on a security key (ADR-146): three credentials, one for each use, and then each of them used once. It
// asks one question at a time and keeps nothing. What it hands out at the end has signed something fresh with the PIN, and
// is still nobody's root key: that takes an event which one of the identity's root keys signs.
//
// NOTHING IN THE ANSWERS SHOWS THAT THE THREE ARE ON ONE SECURITY KEY. So the person has only that one in, and a root key
// that is asked for something first is taken out before the new one is made.
//
// No real security key has been near this.
#pragma once

#include "BrokerCore/SecurityKeyQuestion.h"
#include "Crypto/Hash256.h"
#include "Encoding/Keys.h"
#include "Platform/Port.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

/// Making the three credentials, and using each of them once.
inline constexpr std::uint32_t ROOT_KEY_MAKING_STEPS = 6;
/// How often one question is put again when security keys were asked too often. The launcher lets six be asked in a minute,
/// so a person who is quick meets that limit in the middle. Each time the asker is patient for a while (SecurityKeyAsker.h).
inline constexpr std::uint32_t ROOT_KEY_TOO_SOON_TRIES = 6;

/// The three credentials of a root key.
struct RootKeyCredentials
{
  SecurityKeyCredential signing;
  SecurityKeyCredential recovery;  // gives the secrets that open the recovery key (ADR-136)
  SecurityKeyCredential unlocking; // gives those that unlock a device (ADR-144)

  bool operator==(const RootKeyCredentials&) const = default;
};

/// A root key that the judged key log has, or had, and what this device knows of its credentials. The public half of the one
/// that signs is in the log. Its ID isn't, so a device may not know it.
struct KnownRootKey
{
  Crypto::Hash256 name{};        // of its key group
  bool isStanding = true;        // false for one that was removed or replaced
  SecurityKeyCredential signing; // with an empty ID if that isn't known
  /// False for an ID that came with an answer and that nothing proved since. It still keeps its security key from becoming
  /// a second root key, where it is true, and a key that stands is asked first as if no ID were known.
  bool isIdProven = true;
  std::optional<SecurityKeyCredential> recovery;
  std::optional<SecurityKeyCredential> unlocking;
};

/// What the person is to do now.
struct RootKeyStep
{
  /// Take the key out that was asked, and put the new one in. Nothing goes on before GoOn.
  bool isSwap = false;
  /// The root key that is to be touched, or none for the new one.
  std::optional<Crypto::Hash256> rootKey;
  std::uint32_t step = 0; // of `stepCount`, from 1
  std::uint32_t stepCount = 0;
  /// From the first credential on, one may be left on the security key by whoever gives up.
  bool mayLeaveEntry = false;

  bool operator==(const RootKeyStep&) const = default;
};

/// Why there is no new root key. AlreadyHeld: the key that is in is one already, or was one.
struct RootKeyNotMade
{
  SecurityKeyFault fault = SecurityKeyFault::GivenUp;
  /// A root key whose ID this device doesn't know didn't say it, so nobody can tell whether the new one is that same key.
  bool isOtherUnknown = false;
  /// A credential may have been left on the key. The person may delete an entry of today.
  bool mayLeaveEntry = false;

  bool operator==(const RootKeyNotMade&) const = default;
};

class RootKeyMaker
{
public:
  using Result = std::expected<RootKeyCredentials, RootKeyNotMade>;

  struct Host
  {
    /// SecurityKeyAsker::Ask and GiveUp. What Ask is given is called once: not before Ask returned, and before GiveUp did.
    std::function<bool(SecurityKeyQuestion&&, std::function<void(SecurityKeyResult&&)>&&)> ask;
    std::function<void()> giveUp;
    std::function<void(const RootKeyStep&)> onStep;
    /// The ID with which a root key of the log signed, which was not known before.
    std::function<void(const Crypto::Hash256&, const std::vector<std::uint8_t>&)> onLearned;
    /// Once for each Make, and the last that is heard of it.
    std::function<void(Result&&)> onEnd;
  };

  /// The port outlives it, and so does everything the host's functions reach.
  RootKeyMaker(Platform::Port& _port, Host&& _host) noexcept;
  RootKeyMaker(const RootKeyMaker&) = delete;
  RootKeyMaker& operator=(const RootKeyMaker&) = delete;
  RootKeyMaker(RootKeyMaker&&) = delete;
  RootKeyMaker& operator=(RootKeyMaker&&) = delete;
  ~RootKeyMaker() = default;

  /// `_known` is every root key that the log names, those that count no more included. One that stands and whose ID isn't
  /// known, or isn't proven, is asked for a signature first, so that no security key becomes two root keys. With `_isUnsureAllowed` that is
  /// left out, and the person was told that nobody can tell. False, and nothing is heard, while one is being made.
  [[nodiscard]] bool Make(std::vector<KnownRootKey>&& _known, bool _isUnsureAllowed) noexcept;
  /// The keys were swapped, after a step that asked for it. Otherwise nothing.
  void GoOn() noexcept;
  /// Ends it. The host hears so before this returns.
  void GiveUp() noexcept;
  [[nodiscard]] bool IsMaking() const noexcept;

private:
  struct Making
  {
    std::vector<KnownRootKey> known;
    std::vector<std::size_t> unknown; // places in `known`, which are asked first
    RootKeyCredentials made;
    std::uint32_t step = 0; // the number of the one that is asked, from 1, or 0 while nothing is made
    std::uint32_t stepCount = 0;
    std::uint32_t tooSoonCount = 0;
    bool isSwapping = false;
  };

  /// The number of the step among those of the new key, from 1, or 0 for one that asks a known key.
  [[nodiscard]] static std::uint32_t MakingStep(const Making& _making) noexcept;
  [[nodiscard]] std::optional<SecurityKeyQuestion> QuestionOf(const Making& _making) noexcept;
  void AskStep() noexcept;
  void OnResult(SecurityKeyResult&& _result) noexcept;
  /// True if the answer is what the step asked for, and it is kept.
  [[nodiscard]] bool Take(Making& _making, SecurityKeyResult& _result) noexcept;
  void End(SecurityKeyFault _fault) noexcept;

  Platform::Port& m_port;
  Host m_host;
  Making m_making;
};

/// The key group of a root key whose credential signs with this public half.
[[nodiscard]] Encoding::KeyGroup GroupOf(const SecurityKeyCredential& _signing) noexcept;

/// Asks a root key to sign this. The PIN is needed for all but an approval, and for that one too where the ID isn't known.
[[nodiscard]] SecurityKeyQuestion AskToSign(const SecurityKeyCredential& _signing, const Crypto::Hash256& _subject,
                                            bool _isPinRequired) noexcept;

} // namespace Neuron::BrokerCore
