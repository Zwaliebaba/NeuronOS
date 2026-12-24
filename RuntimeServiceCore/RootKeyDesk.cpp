// RuntimeServiceCore/RootKeyDesk.cpp
#include "pch.h"
#include "RuntimeServiceCore/RootKeyDesk.h"

#include <string_view>
#include <utility>

namespace Neuron::RuntimeServiceCore
{
namespace
{

using Views::RootKeyStage;

[[nodiscard]] std::string_view EndWords(RootKeyStage _stage) noexcept
{
  switch (_stage)
  {
  case RootKeyStage::NotAnswered:
    return "No key was touched. Nothing was done.";
  case RootKeyStage::AlreadyYours:
    return "That security key holds a root key of yours, or held one. Nothing was done: take another one.";
  case RootKeyStage::NotUsable:
    return "NeuronCore can’t use that security key. Nothing was done.";
  case RootKeyStage::NotPossible:
    return "A security key can’t be asked here. Nothing was done.";
  case RootKeyStage::TooSoon:
    return "Your security keys were asked too often. Nothing was done: try it again later.";
  case RootKeyStage::Touch:
  case RootKeyStage::SwapKeys:
  case RootKeyStage::Done:
    break;
  }
  return "The key gave nothing that can be used. Nothing was done.";
}

} // namespace

RootKeyDesk::RootKeyDesk(Host _host, RootKeys* _keys) noexcept
  : m_host(std::move(_host)),
    m_keys(_keys)
{
}

bool RootKeyDesk::IsStandIn() const noexcept
{
  return m_keys != nullptr && m_keys->IsStandIn();
}

std::vector<Crypto::Hash256> RootKeyDesk::Keys() const noexcept
{
  return m_keys != nullptr ? m_keys->Keys() : std::vector<Crypto::Hash256>{};
}

bool RootKeyDesk::IsReady() noexcept
{
  if (m_keys == nullptr)
  {
    m_host.say("This takes your security key, and this build can’t use one yet.", true);
  }
  else if (m_shown)
  {
    m_host.say("Something else waits for a security key. Finish that first, or give it up.", true);
  }
  return m_keys != nullptr && !m_shown;
}

const std::optional<Views::ShownKeyStep>& RootKeyDesk::Shown() const noexcept
{
  return m_shown;
}

std::uint64_t RootKeyDesk::Begin(const Views::ShownKeyStep& _step) noexcept
{
  m_shown = _step;
  m_host.onChanged();
  return ++m_try;
}

bool RootKeyDesk::Take(std::uint64_t _try, const RootKeyProgress& _progress, bool _hasResult) noexcept
{
  if (_try != m_try || !m_shown)
  {
    return false;
  }
  if (_progress.stage == RootKeyStage::Touch || _progress.stage == RootKeyStage::SwapKeys)
  {
    m_shown->stage = _progress.stage;
    m_shown->step = _progress.step;
    m_shown->stepCount = _progress.stepCount;
    m_host.onChanged();
    return false;
  }
  m_shown.reset();
  m_host.onChanged();
  if (_progress.stage == RootKeyStage::Done && _hasResult)
  {
    return true;
  }
  m_host.say(std::string(EndWords(_progress.stage)), true);
  return false;
}

void RootKeyDesk::Make(std::function<void(const Encoding::KeyGroup&)> _onMade) noexcept
{
  if (!IsReady())
  {
    return;
  }
  m_keys->Make(
    [this, life = std::weak_ptr(m_life), number = Begin({}), onMade = std::move(_onMade)](const RootKeyProgress& _progress,
                                                                                          const Encoding::KeyGroup* _made)
    {
      if (!life.expired() && Take(number, _progress, _made != nullptr))
      {
        onMade(*_made);
      }
    });
}

void RootKeyDesk::Sign(const Signing& _signing, std::span<const std::uint8_t> _record,
                       std::function<void(const std::vector<std::uint8_t>&)> _onSigned) noexcept
{
  if (!IsReady())
  {
    return;
  }
  m_keys->Sign(_signing.rootKey, _signing.kind, _record,
               [this, life = std::weak_ptr(m_life), number = Begin({.rootKey = _signing.rootKey, .hasOther = _signing.hasOther}),
                onSigned = std::move(_onSigned)](const RootKeyProgress& _progress, const std::vector<std::uint8_t>* _signatures)
               {
                 if (!life.expired() && Take(number, _progress, _signatures != nullptr))
                 {
                   onSigned(*_signatures);
                 }
               });
}

void RootKeyDesk::GoOn() noexcept
{
  if (m_shown && m_shown->stage == RootKeyStage::SwapKeys)
  {
    m_shown->stage = RootKeyStage::Touch;
    m_host.onChanged();
    m_keys->GoOn();
  }
}

void RootKeyDesk::GiveUp() noexcept
{
  if (!m_shown)
  {
    return;
  }
  // Said at once: what the key still answers is for nobody.
  ++m_try;
  m_shown.reset();
  m_host.onChanged();
  m_host.say(std::string(EndWords(RootKeyStage::NotAnswered)), false);
  m_keys->GiveUp();
}

} // namespace Neuron::RuntimeServiceCore
