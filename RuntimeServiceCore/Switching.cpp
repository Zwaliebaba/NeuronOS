// RuntimeServiceCore/Switching.cpp
#include "pch.h"
#include "RuntimeServiceCore/Switching.h"

#include "Encoding/KeyEvent.h"

#include <algorithm>
#include <type_traits>
#include <utility>
#include <variant>

namespace Neuron::RuntimeServiceCore
{
namespace
{

using Crypto::Hash256;
using Views::ShownSwitch;
using Views::ShownSwitchEvent;
using Views::ShownSwitchKey;
using Views::SwitchStage;

// The place of a body in Encoding::KeyEventBody, from 1, as a KnownEvent tells it.
constexpr std::uint8_t KIND_INCEPTION = 1;
constexpr std::uint8_t KIND_SUSPENSION = 3;
static_assert(std::is_same_v<std::variant_alternative_t<KIND_INCEPTION - 1, Encoding::KeyEventBody>, Encoding::Inception>);
static_assert(std::is_same_v<std::variant_alternative_t<KIND_SUSPENSION - 1, Encoding::KeyEventBody>, Encoding::SuspendDevice>);

/// What no root key signed, or what nothing rests on but the identity itself: a switch can't leave it unnamed.
[[nodiscard]] bool CanBeLeftOut(std::uint8_t _kind) noexcept
{
  return _kind != KIND_INCEPTION && _kind != KIND_SUSPENSION;
}

[[nodiscard]] ShownSwitchKey* FindKey(ShownSwitch& _shown, const Hash256& _rootKey) noexcept
{
  const auto found = std::ranges::find(_shown.keys, _rootKey, &ShownSwitchKey::rootKey);
  return found == _shown.keys.end() ? nullptr : &*found;
}

/// The root keys that the broker is told were not yours, in ascending order.
[[nodiscard]] std::vector<Hash256> KeysNotYours(const ShownSwitch& _shown) noexcept
{
  std::vector<Hash256> keys;
  for (const ShownSwitchKey& key : _shown.keys)
  {
    // One that was made for this switch is in no log, and the broker would not know its name.
    if ((key.isNotYours || key.isOfNotYours) && !key.isNew && keys.size() < Encoding::NOT_YOUR_KEYS_MAX)
    {
      keys.push_back(key.rootKey);
    }
  }
  std::ranges::sort(keys);
  return keys;
}

/// The root key that signs beside the fallback key: one of yours that the log knows and that is here. Whether it is a
/// root key in the past that the switch names, the broker says. One that stays first, and of those one that counts now.
[[nodiscard]] std::optional<Hash256> ChooseSigner(const ShownSwitch& _shown) noexcept
{
  const ShownSwitchKey* best = nullptr;
  const auto rank = [](const ShownSwitchKey& _key) { return (_key.stays ? 2 : 0) + (_key.counts ? 1 : 0); };
  for (const ShownSwitchKey& key : _shown.keys)
  {
    if (key.isHere && !key.isNew && !key.isNotYours && !key.isOfNotYours && (best == nullptr || rank(key) > rank(*best)))
    {
      best = &key;
    }
  }
  return best == nullptr ? std::nullopt : std::optional(best->rootKey);
}

} // namespace

Switching::Switching(Host _host) noexcept
  : m_host(std::move(_host))
{
}

const std::optional<ShownSwitch>& Switching::Shown() const noexcept
{
  return m_shown;
}

void Switching::Begin() noexcept
{
  Stop();
  AskWhatThereIs(m_shown.emplace());
}

void Switching::Stop() noexcept
{
  ++m_count;
  const bool wasShown = m_shown.has_value();
  m_shown.reset();
  m_groups.clear();
  m_fallbackKey = {};
  m_nextFallbackCommitment = {};
  m_signer = {};
  if (wasShown)
  {
    m_host.onChanged();
  }
}

void Switching::AskWhatThereIs(ShownSwitch& _shown) noexcept
{
  _shown.isAsking = true;
  m_host.onChanged();
  m_host.ask(Encoding::AskEvents{.notYourKeys = KeysNotYours(_shown)},
             [this, count = ++m_count](const Encoding::OwnerAnswer& _answer, const Encoding::IdentityResult* _result)
             {
               if (count != m_count || !m_shown)
               {
                 return; // an answer to a try before this one
               }
               m_shown->isAsking = false;
               if (const auto* known = _result != nullptr ? std::get_if<Encoding::EventsKnown>(_result) : nullptr)
               {
                 Take(*m_shown, *known);
               }
               else
               {
                 m_host.sayRefused(_answer);
               }
               m_host.onChanged();
             });
}

void Switching::Take(ShownSwitch& _shown, const Encoding::EventsKnown& _known) noexcept
{
  ShownSwitch& shown = _shown;
  const std::vector<ShownSwitchKey> before = std::move(shown.keys);
  const std::vector<ShownSwitchEvent> eventsBefore = std::move(shown.events);
  shown.keys.clear();
  shown.events.clear();
  shown.isContested = _known.isContested;
  const std::vector<Hash256> here = m_host.keysHere();
  for (const Encoding::KnownRootKey& known : _known.rootKeys)
  {
    const auto name = Encoding::NameOf(known.group);
    if (!name)
    {
      continue;
    }
    ShownSwitchKey key{.rootKey = *name, .counts = known.counts, .namedBy = known.namedBy, .broughtInBy = known.broughtInBy};
    key.isHere = std::ranges::contains(here, *name);
    if (const auto was = std::ranges::find(before, *name, &ShownSwitchKey::rootKey); was != before.end())
    {
      key.isNotYours = was->isNotYours;
      key.stays = was->stays;
    }
    m_groups.insert_or_assign(*name, known.group);
    shown.keys.push_back(key);
  }
  // Those that were made for this switch, behind the ones that the log knows. One that the log knows by now is no new
  // one any more.
  for (const ShownSwitchKey& was : before)
  {
    if (was.isNew && FindKey(shown, was.rootKey) == nullptr)
    {
      shown.keys.push_back(was);
    }
  }
  for (const Encoding::KnownEvent& known : _known.events)
  {
    if (!CanBeLeftOut(known.kind))
    {
      continue;
    }
    ShownSwitchEvent event{.event = known.event,
                           .kind = known.kind,
                           .signer = known.signer,
                           .subject = known.subject,
                           .counts = known.counts,
                           .isKept = known.isKept};
    if (const auto was = std::ranges::find(eventsBefore, known.event, &ShownSwitchEvent::event); was != eventsBefore.end())
    {
      event.isNotYours = was->isNotYours;
    }
    shown.events.push_back(event);
  }
  Settle(shown);
}

void Switching::Settle(ShownSwitch& _shown) noexcept
{
  ShownSwitch& shown = _shown;
  shown.stage = SwitchStage::Choosing;
  shown.prepared.reset();
  m_signer = {};
  for (ShownSwitchKey& key : shown.keys)
  {
    key.isOfNotYours = false;
  }
  for (ShownSwitchEvent& event : shown.events)
  {
    event.isOfNotYours = false;
  }
  const auto isNotYours = [&shown](const Hash256& _rootKey)
  {
    const auto found = std::ranges::find(shown.keys, _rootKey, &ShownSwitchKey::rootKey);
    return found != shown.keys.end() && (found->isNotYours || found->isOfNotYours);
  };
  // A key that was none of yours brought in nothing of yours, and signed nothing of yours. And an event that was not
  // yours brought in no key of yours. Until nothing more follows.
  for (bool hasGrown = true; hasGrown;)
  {
    hasGrown = false;
    for (ShownSwitchEvent& event : shown.events)
    {
      // Of a key that the person named themselves, nothing follows for what it signed: such a key may have been
      // theirs once, and then what it signed before it was stolen is theirs. They say so event by event.
      const auto broughtIn = std::ranges::find(shown.keys, event.event, &ShownSwitchKey::namedBy);
      const auto signer = std::ranges::find(shown.keys, event.signer, &ShownSwitchKey::rootKey);
      const bool bringsSuchAKeyIn = broughtIn != shown.keys.end() && broughtIn->isOfNotYours;
      const bool isBySuchAKey = signer != shown.keys.end() && signer->isOfNotYours;
      if (!event.isOfNotYours && (bringsSuchAKeyIn || isBySuchAKey))
      {
        event.isOfNotYours = true;
        hasGrown = true;
      }
    }
    for (ShownSwitchKey& key : shown.keys)
    {
      if (key.isOfNotYours || key.namedBy == Hash256{})
      {
        continue;
      }
      const auto namedBy = std::ranges::find(shown.events, key.namedBy, &ShownSwitchEvent::event);
      const bool isByAnEvent = namedBy != shown.events.end() && (namedBy->isNotYours || namedBy->isOfNotYours);
      if (isByAnEvent || isNotYours(key.broughtInBy))
      {
        key.isOfNotYours = true;
        hasGrown = true;
      }
    }
  }
  for (ShownSwitchKey& key : shown.keys)
  {
    key.stays = key.stays && !key.isNotYours && !key.isOfNotYours;
  }
  // Whatever was to come back is asked anew of what is prepared next.
  shown.broughtBack.clear();
}

void Switching::SayOfKey(const Hash256& _rootKey, bool _isNotYours) noexcept
{
  if (!m_shown || m_shown->isAsking)
  {
    return;
  }
  ShownSwitch& shown = *m_shown;
  ShownSwitchKey* const key = FindKey(shown, _rootKey);
  if (key == nullptr || key->isNew || key->isNotYours == _isNotYours)
  {
    return;
  }
  key->isNotYours = _isNotYours;
  Settle(shown);
  // What the broker kept of that key's events is listed no more, or again.
  AskWhatThereIs(shown);
}

void Switching::SayOfEvent(const Hash256& _event, bool _isNotYours) noexcept
{
  if (!m_shown || m_shown->isAsking)
  {
    return;
  }
  ShownSwitch& shown = *m_shown;
  const auto event = std::ranges::find(shown.events, _event, &ShownSwitchEvent::event);
  if (event == shown.events.end() || event->isNotYours == _isNotYours)
  {
    return;
  }
  event->isNotYours = _isNotYours;
  const std::vector<Hash256> before = KeysNotYours(shown);
  Settle(shown);
  if (KeysNotYours(shown) != before)
  {
    AskWhatThereIs(shown);
    return;
  }
  m_host.onChanged();
}

void Switching::Keep(const Hash256& _rootKey, bool _stays) noexcept
{
  if (!m_shown || m_shown->isAsking)
  {
    return;
  }
  ShownSwitch& shown = *m_shown;
  ShownSwitchKey* const key = FindKey(shown, _rootKey);
  if (key == nullptr || key->stays == _stays || (_stays && (key->isNotYours || key->isOfNotYours)))
  {
    return;
  }
  key->stays = _stays;
  Settle(shown);
  m_host.onChanged();
}

void Switching::AddNew(const Encoding::KeyGroup& _rootKey) noexcept
{
  const auto name = Encoding::NameOf(_rootKey);
  if (!m_shown || m_shown->isAsking || !name)
  {
    return;
  }
  ShownSwitch& shown = *m_shown;
  if (FindKey(shown, *name) != nullptr)
  {
    return;
  }
  m_groups.insert_or_assign(*name, _rootKey);
  shown.keys.push_back({.rootKey = *name, .isHere = true, .isNew = true, .stays = true});
  Settle(shown);
  m_host.onChanged();
}

void Switching::BringBack(const Hash256& _device, bool _comesBack) noexcept
{
  if (!m_shown || m_shown->isAsking || m_shown->stage != SwitchStage::Prepared || !m_shown->prepared)
  {
    return;
  }
  ShownSwitch& shown = *m_shown;
  std::vector<Hash256>& broughtBack = shown.broughtBack;
  const bool isIn = std::ranges::contains(broughtBack, _device);
  // Only a device that the broker listed as held, or one that was brought back already.
  if (isIn == _comesBack || (_comesBack && !std::ranges::contains(shown.prepared->devicesHeld, _device)) ||
      (_comesBack && broughtBack.size() >= Encoding::KNOWN_DEVICES_MAX))
  {
    return;
  }
  if (_comesBack)
  {
    broughtBack.push_back(_device);
    std::ranges::sort(broughtBack);
  }
  else
  {
    std::erase(broughtBack, _device);
  }
  AskPrepared(shown);
}

bool Switching::CanPrepare() const noexcept
{
  return m_shown && !m_shown->isAsking && m_shown->stage == SwitchStage::Choosing &&
         std::ranges::count(m_shown->keys, true, &ShownSwitchKey::stays) == static_cast<std::ptrdiff_t>(ROOT_KEYS_AFTER) &&
         ChooseSigner(*m_shown).has_value();
}

void Switching::Prepare(const Encoding::KeyGroup& _fallbackKey, const Hash256& _nextFallbackCommitment) noexcept
{
  if (!m_shown || !CanPrepare())
  {
    return;
  }
  const std::optional<Hash256> signer = ChooseSigner(*m_shown);
  if (!signer)
  {
    return;
  }
  m_fallbackKey = _fallbackKey;
  m_nextFallbackCommitment = _nextFallbackCommitment;
  m_signer = *signer;
  AskPrepared(*m_shown);
}

void Switching::AskPrepared(ShownSwitch& _shown) noexcept
{
  Encoding::SwitchWish wish{.fallbackKey = m_fallbackKey,
                            .rootKeys = {},
                            .nextFallbackCommitment = m_nextFallbackCommitment,
                            .notYours = {},
                            .notYourKeys = KeysNotYours(_shown),
                            .broughtBack = _shown.broughtBack};
  for (const ShownSwitchKey& key : _shown.keys)
  {
    if (const auto group = m_groups.find(key.rootKey); key.stays && group != m_groups.end())
    {
      wish.rootKeys.push_back(group->second);
    }
  }
  std::ranges::sort(wish.rootKeys, {}, [](const Encoding::KeyGroup& _group) { return Encoding::NameOf(_group).value_or(Hash256{}); });
  for (const ShownSwitchEvent& event : _shown.events) // in ascending order already
  {
    if ((event.isNotYours || event.isOfNotYours) && wish.notYours.size() < Encoding::SWITCH_NAMES_MAX)
    {
      wish.notYours.push_back(event.event);
    }
  }
  _shown.isAsking = true;
  m_host.onChanged();
  m_host.ask(Encoding::AskPrepare{.rootKey = m_signer, .wish = std::move(wish)},
             [this, count = ++m_count](const Encoding::OwnerAnswer& _answer, const Encoding::IdentityResult* _result)
             {
               if (count != m_count || !m_shown)
               {
                 return; // an answer to a try before this one
               }
               ShownSwitch& shown = *m_shown;
               shown.isAsking = false;
               if (const auto* prepared = _result != nullptr ? std::get_if<Encoding::SwitchPrepared>(_result) : nullptr)
               {
                 shown.prepared = *prepared;
                 shown.stage = SwitchStage::Prepared;
               }
               else
               {
                 shown.prepared.reset();
                 shown.stage = SwitchStage::Choosing;
                 m_host.sayRefused(_answer);
               }
               m_host.onChanged();
             });
}

const std::vector<std::uint8_t>& Switching::Event() const noexcept
{
  if (!m_shown || m_shown->stage != SwitchStage::Prepared || !m_shown->prepared)
  {
    return m_noEvent;
  }
  return m_shown->prepared->event;
}

const Hash256& Switching::Signer() const noexcept
{
  return m_signer;
}

std::vector<Hash256> Switching::ToShow() const noexcept
{
  std::vector<Hash256> keys;
  if (!m_shown)
  {
    return keys;
  }
  for (const ShownSwitchKey& key : m_shown->keys)
  {
    if (key.stays && key.rootKey != m_signer)
    {
      keys.push_back(key.rootKey);
    }
  }
  std::ranges::sort(keys);
  return keys;
}

void Switching::Submit(std::vector<std::uint8_t> _signatures, std::vector<std::uint8_t> _shown) noexcept
{
  if (!m_shown || m_shown->isAsking || Event().empty())
  {
    return;
  }
  m_shown->isAsking = true;
  m_host.onChanged();
  m_host.ask(Encoding::AskSubmitSwitch{.event = {.record = Event(), .signatures = std::move(_signatures)}, .shown = std::move(_shown)},
             [this, count = ++m_count](const Encoding::OwnerAnswer& _answer, const Encoding::IdentityResult* _result)
             {
               if (count != m_count || !m_shown)
               {
                 return; // an answer to a try before this one
               }
               m_shown->isAsking = false;
               const auto* taken = _result != nullptr ? std::get_if<Encoding::EventSubmitted>(_result) : nullptr;
               if (taken != nullptr && taken->verdict == Encoding::RecordVerdict::Taken)
               {
                 m_shown->stage = SwitchStage::Taken;
               }
               else
               {
                 // What was prepared is as it was: the person may try again, with a key that was not at hand.
                 m_host.sayRefused(_answer);
               }
               m_host.onChanged();
             });
}

} // namespace Neuron::RuntimeServiceCore
