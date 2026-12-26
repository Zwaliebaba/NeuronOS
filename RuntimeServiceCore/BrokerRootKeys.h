// RuntimeServiceCore/BrokerRootKeys.h
//
// Your root keys on security keys, which the broker alone reaches (ADR-146). It has one made or something signed at the
// broker's desk for root keys (Encoding/RootKeyDesk.h), and asks there how it goes until it has ended. The runtime sees no
// secret of a security key and no credential: what comes back is a key group or the bytes of a signature, and both are
// judged where they are handed in.
//
// What is to be signed goes to the broker whole, and the broker signs only what it prepared itself. So nothing here decides
// what a root key signs.
#pragma once

#include "Encoding/OwnerRequest.h"
#include "Encoding/RootKeyDesk.h"
#include "RuntimeServiceCore/RootKeys.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

class BrokerRootKeys final : public RootKeys
{
public:
  /// The result is null where the desk refused, gave no answer, or gave one that doesn't read.
  using OnAnswer = std::function<void(const Encoding::OwnerAnswer&, const Encoding::RootKeyResult*)>;
  /// What it needs of its host, which outlives it.
  struct Host
  {
    std::function<void(const Encoding::RootKeyRequest&, OnAnswer)> ask;
    std::function<std::uint64_t()> nowNanoseconds; // of the monotonic clock
    std::function<void()> onKeysChanged;
  };

  /// How long after an answer it is asked again how it goes.
  static constexpr std::uint64_t ASK_AGAIN_NANOSECONDS = 250'000'000;
  /// So many times in a row the desk may be busy or silent. Then it is given up.
  static constexpr std::uint32_t UNANSWERED_MAX = 20;

  explicit BrokerRootKeys(Host _host) noexcept;

  /// Asks the broker which root keys it can ask. Until that is answered there are those of the last answer, or none.
  void AskWhichKeys() noexcept;
  void OnTime() noexcept;
  /// Zero for none.
  [[nodiscard]] std::uint64_t NextNanoseconds() const noexcept;

  [[nodiscard]] std::vector<Crypto::Hash256> Keys() const noexcept override;
  [[nodiscard]] bool IsStandIn() const noexcept override;
  void Make(bool _isUnsureAllowed, OnMade _onProgress) noexcept override;
  void Sign(const Crypto::Hash256& _rootKey, SignedKind _kind, std::span<const std::uint8_t> _record,
            OnSigned _onProgress) noexcept override;
  void GoOn() noexcept override;
  void GiveUp() noexcept override;
  /// Nothing: the broker asks a security key for its secrets itself.
  [[nodiscard]] std::optional<LockSecret> SecretOfLock(const Crypto::Hash256& _rootKey, const Crypto::Hash256& _salt) noexcept override;
  [[nodiscard]] std::optional<LockSecret> SecretForNewLock(const Crypto::Hash256& _rootKey) noexcept override;

private:
  /// What is under way.
  struct Asked
  {
    std::uint64_t number = 0;
    Encoding::RootKeyRequest begin; // asked again under the same number until the desk has answered it once
    bool isBegun = false;
    bool isGoingOn = false;          // the person swapped the keys, and the desk hasn't said yet that it knows
    std::uint32_t unanswered = 0;    // in a row
    std::uint64_t atNanoseconds = 0; // when it is asked again. Zero while an answer is waited for
    std::optional<RootKeyProgress> said;
    OnMade onMade;
    OnSigned onSigned;
  };

  void Begin(Encoding::RootKeyRequest _request, OnMade _onMade, OnSigned _onSigned) noexcept;
  [[nodiscard]] std::uint64_t NewNumber() noexcept;
  void Send(const Encoding::RootKeyRequest& _request, bool _isGoOn = false) noexcept;
  void Take(const Encoding::OwnerAnswer& _answer, const Encoding::RootKeyResult* _result) noexcept;
  void TakeProgress(const Encoding::RootKeyProgress& _progress) noexcept;
  void Say(const RootKeyProgress& _progress) noexcept;
  /// Ends it here, and has the desk give it up.
  void End(Views::RootKeyStage _stage) noexcept;
  void EndWith(const RootKeyProgress& _progress, const Encoding::KeyGroup* _made, const std::vector<std::uint8_t>* _signatures) noexcept;

  Host m_host;
  std::vector<Crypto::Hash256> m_keys;
  std::uint64_t m_whichKeys = 0; // counts the questions for them: an earlier one's answer is for nobody
  std::uint64_t m_lastNumber = 0;
  std::optional<Asked> m_asked;
};

} // namespace Neuron::RuntimeServiceCore
