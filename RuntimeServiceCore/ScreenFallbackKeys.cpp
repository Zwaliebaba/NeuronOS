// RuntimeServiceCore/ScreenFallbackKeys.cpp
#include "pch.h"
#include "RuntimeServiceCore/ScreenFallbackKeys.h"

#include "PCode/Outcome.h"

#include <algorithm>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

ScreenFallbackKeys::ScreenFallbackKeys(CallBook& _calls) noexcept
  : m_calls(_calls)
{
}

bool ScreenFallbackKeys::IsStandIn() const noexcept
{
  return false;
}

void ScreenFallbackKeys::Ask(const Encoding::RuntimeToScreen& _request) noexcept
{
  m_calls.AskScreen(_request,
                    [this](std::optional<Encoding::RuntimeToScreenAnswer>&& _answer)
                    {
                      if (!_answer || _answer->outcome != PCode::Outcome::Done)
                      {
                        Fail(); // no screen, or one that knows nothing of it
                      }
                    });
}

void ScreenFallbackKeys::Fail() noexcept
{
  m_opened.reset();
  if (auto onOpened = std::exchange(m_onOpened, nullptr))
  {
    onOpened(nullptr);
  }
  if (auto onNext = std::exchange(m_onNext, nullptr))
  {
    onNext(nullptr);
  }
  if (auto onSigned = std::exchange(m_onSigned, nullptr))
  {
    onSigned(nullptr);
  }
}

void ScreenFallbackKeys::Open(std::span<const Crypto::Hash256> _commitments, OnOpened _onOpened) noexcept
{
  if (m_opened)
  {
    const Encoding::KeyGroup opened = *m_opened;
    _onOpened(&opened);
    return;
  }
  if (_commitments.empty() || m_onOpened || m_onNext || m_onSigned)
  {
    _onOpened(nullptr);
    return;
  }
  m_onOpened = std::move(_onOpened);
  const std::size_t count = std::min(_commitments.size(), Encoding::ASKED_COMMITMENTS_MAX);
  Ask(Encoding::AskFallbackKey{.commitments = {_commitments.begin(), _commitments.begin() + static_cast<std::ptrdiff_t>(count)}});
}

void ScreenFallbackKeys::MakeNext(OnNext _onNext) noexcept
{
  if (!m_opened || m_onOpened || m_onNext || m_onSigned)
  {
    _onNext(nullptr);
    return;
  }
  m_onNext = std::move(_onNext);
  Ask(Encoding::AskNextFallbackKey{});
}

void ScreenFallbackKeys::Sign(const Crypto::Hash256& _name, OnSigned _onSigned) noexcept
{
  if (m_onOpened || m_onNext || m_onSigned)
  {
    _onSigned(nullptr);
    return;
  }
  // Also without an opened key: the screen keeps the signature it made, and gives it again for the same name.
  m_onSigned = std::move(_onSigned);
  Ask(Encoding::AskFallbackSignature{.name = _name});
}

void ScreenFallbackKeys::GiveUp() noexcept
{
  m_opened.reset();
  m_onOpened = nullptr;
  m_onNext = nullptr;
  m_onSigned = nullptr;
  m_calls.AskScreen(Encoding::ForgetFallbackKey{}, [](std::optional<Encoding::RuntimeToScreenAnswer>&&) {});
}

void ScreenFallbackKeys::OnSaid(const Encoding::ScreenToRuntime& _said) noexcept
{
  if (const auto* opened = std::get_if<Encoding::FallbackKeyOpened>(&_said))
  {
    if (auto onOpened = std::exchange(m_onOpened, nullptr))
    {
      m_opened.emplace();
      m_opened->keys.push_back({.algorithm = opened->algorithm, .bytes = opened->publicKey});
      const Encoding::KeyGroup group = *m_opened;
      onOpened(&group);
    }
  }
  else if (const auto* made = std::get_if<Encoding::NextFallbackKeyMade>(&_said))
  {
    if (auto onNext = std::exchange(m_onNext, nullptr))
    {
      onNext(&made->commitment);
    }
  }
  else if (const auto* signedBy = std::get_if<Encoding::FallbackKeySigned>(&_said))
  {
    // Signed or not, the screen has forgotten the key.
    m_opened.reset();
    if (auto onSigned = std::exchange(m_onSigned, nullptr))
    {
      onSigned(signedBy->record.empty() ? nullptr : &signedBy->record);
    }
  }
  else if (std::holds_alternative<Encoding::FallbackKeyGivenUp>(_said))
  {
    Fail();
  }
}

void ScreenFallbackKeys::OnScreenGone() noexcept
{
  Fail();
}

} // namespace Neuron::RuntimeServiceCore
