// RuntimeServiceCore/ScreenFallbackKeys.h
//
// The fallback key as the product holds it (ADR-158): in the screen's process, for one sitting, and nowhere else. This
// passes on what the page of the switch asks, and takes what the screen says came of it. The key is never here: what
// comes back is its public half, the commitment to the next key, and a signature.
//
// A key that was opened stays opened until it has signed or the sitting is given up, so that preparing a switch again
// does not have the person type it again.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Keys.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "RuntimeServiceCore/FallbackKeys.h"

#include <functional>
#include <optional>
#include <span>

namespace Neuron::RuntimeServiceCore
{

class ScreenFallbackKeys final : public FallbackKeys
{
public:
  /// Whether the screen heard what was asked. It says nothing of what comes of it.
  using OnHeard = std::function<void(bool)>;
  /// Asks the screen. The answer comes later, and where there is no screen it is that nothing was heard.
  using AskScreen = std::function<void(const Encoding::RuntimeToScreen&, OnHeard)>;

  /// `_onTyped` is called when a person has typed the key that was asked for. The runtime hears no key of that, which
  /// goes to the screen's own window, so this is how it knows that somebody is here (ADR-144). Empty for nobody.
  explicit ScreenFallbackKeys(AskScreen _ask, std::function<void()> _onTyped = {}) noexcept;

  [[nodiscard]] bool IsStandIn() const noexcept override;
  void Open(std::span<const Crypto::Hash256> _commitments, OnOpened _onOpened) noexcept override;
  void MakeNext(OnNext _onNext) noexcept override;
  void Sign(const Crypto::Hash256& _name, OnSigned _onSigned) noexcept override;
  void GiveUp() noexcept override;

  /// What the screen said of a sitting. Whoever waited for it is answered.
  void OnSaid(const Encoding::ScreenToRuntime& _said) noexcept;
  /// The screen is gone, and the key with it. Whoever waited is answered with nothing.
  void OnScreenGone() noexcept;

private:
  void Ask(const Encoding::RuntimeToScreen& _request) noexcept;
  /// Answers everything that waits with nothing, and holds nothing for opened.
  void Fail() noexcept;

  AskScreen m_ask;
  std::function<void()> m_onTyped;
  std::optional<Encoding::KeyGroup> m_opened;
  OnOpened m_onOpened;
  OnNext m_onNext;
  OnSigned m_onSigned;
};

} // namespace Neuron::RuntimeServiceCore
