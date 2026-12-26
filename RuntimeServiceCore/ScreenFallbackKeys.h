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
#include "RuntimeServiceCore/CallBook.h"
#include "RuntimeServiceCore/FallbackKeys.h"

#include <optional>
#include <span>

namespace Neuron::RuntimeServiceCore
{

class ScreenFallbackKeys final : public FallbackKeys
{
public:
  /// The calls outlive this.
  explicit ScreenFallbackKeys(CallBook& _calls) noexcept;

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

  CallBook& m_calls;
  std::optional<Encoding::KeyGroup> m_opened;
  OnOpened m_onOpened;
  OnNext m_onNext;
  OnSigned m_onSigned;
};

} // namespace Neuron::RuntimeServiceCore
