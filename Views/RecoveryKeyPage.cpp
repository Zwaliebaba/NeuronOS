// Views/RecoveryKeyPage.cpp
//
// The recovery key at a home device (ADR-136, ADR-137): which root keys have a lock of its private half, and a warning
// for each that has none, since that one can't open your work after every device is lost.
#include "pch.h"
#include "Views/WorkspaceView.h"

#include "Views/PageParts.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::Views
{
namespace
{

constexpr TextLook BAD{.sizeUnits = 14, .weight = 700, .color = Palette::DANGER};

/// What stands under a root key.
struct LockStanding
{
  bool isOwn = false;     // this device made the lock, or opened it: it is known to open
  bool isStandIn = false; // made with bytes of a test in place of a security key's secret
  std::vector<Crypto::Hash256> brought;
};

[[nodiscard]] LockStanding StandingOf(const Encoding::RecoveryKeyState& _state, const Crypto::Hash256& _rootKey) noexcept
{
  LockStanding standing;
  for (const Encoding::ShownLock& lock : _state.locks)
  {
    if (lock.rootKey != _rootKey)
    {
      continue;
    }
    standing.isStandIn = standing.isStandIn || lock.kind == Encoding::LockSecretKind::StandIn;
    if (!lock.ofDevice)
    {
      standing.isOwn = true;
    }
    else if (!std::ranges::contains(standing.brought, *lock.ofDevice))
    {
      standing.brought.push_back(*lock.ofDevice);
    }
  }
  return standing;
}

} // namespace

std::size_t RootKeysWithoutLock(const ShownWorkspace& _workspace) noexcept
{
  if (!_workspace.recoveryKey)
  {
    return 0;
  }
  return static_cast<std::size_t>(
    std::ranges::count_if(_workspace.rootKeys, [&](const Crypto::Hash256& _key)
                          { return !std::ranges::contains(_workspace.recoveryKey->locks, _key, &Encoding::ShownLock::rootKey); }));
}

namespace
{

[[nodiscard]] bool HasSureLock(const Encoding::RecoveryKeyState& _state, const Crypto::Hash256& _rootKey) noexcept
{
  return std::ranges::any_of(_state.locks, [&](const Encoding::ShownLock& _lock) { return _lock.rootKey == _rootKey && !_lock.ofDevice; });
}

} // namespace

std::size_t RootKeysWithoutSureLock(const ShownWorkspace& _workspace) noexcept
{
  return _workspace.recoveryKey ? static_cast<std::size_t>(std::ranges::count_if(_workspace.rootKeys, [&](const Crypto::Hash256& _key)
                                                                                 { return !HasSureLock(*_workspace.recoveryKey, _key); }))
                                : 0;
}

std::string_view LastLockWords(const ShownWorkspace& _workspace, const Crypto::Hash256& _replaced) noexcept
{
  if (!_workspace.recoveryKey)
  {
    return "This device doesn’t know whether a root key that you keep opens the recovery key. If only this one does and it is gone, your "
           "work can’t be opened after you lost every device. Look at a device that keeps all your work first.";
  }
  const auto isKept = [&](const Crypto::Hash256& _key) { return _key != _replaced; };
  if (std::ranges::any_of(_workspace.rootKeys,
                          [&](const Crypto::Hash256& _key) { return isKept(_key) && HasSureLock(*_workspace.recoveryKey, _key); }))
  {
    return {};
  }
  if (std::ranges::none_of(_workspace.rootKeys, isKept))
  {
    return "Keep the old key until the new one has a lock of the recovery key. Until then no other one opens it, and without it your "
           "work can’t be opened after you lost every device.";
  }
  return "No root key that you keep has a lock of the recovery key that this device made or opened. Without one, your work can’t be opened "
         "after you lost every device, and nobody can make one later if this key is gone. Open the recovery key and lock it for the key "
         "you keep first.";
}

std::int32_t WorkspaceView::DrawRecoveryKey(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept
{
  std::int32_t y = MARGIN + _maker.Paragraph("The recovery key", MARGIN, MARGIN, _width, TITLE) + 8;
  const auto say = [&](std::string_view _words, const TextLook& _look) { y += _maker.Paragraph(_words, MARGIN, y, _width, _look) + 8; };
  if (!_workspace.recoveryKey)
  {
    say("This device keeps no lock of it, or how it stands is not known yet. Only a device with all your work keeps one.", QUIET);
    return y;
  }
  const Encoding::RecoveryKeyState& state = *_workspace.recoveryKey;
  say("Everything you write can be opened with your devices’ own keys, and with this one. After you lost every device, only this one is "
      "left. It lies locked on your devices and in the backup, once for each root key, and a root key opens its own lock.",
      QUIET);
  if (state.isOpen)
  {
    say("It is open on this device now, for an hour at most. Until then whoever uses this device can open what was meant for your lost "
        "devices.",
        BOLD);
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = Control::CloseRecoveryKey}, "Close it now", ButtonLook::Main);
    y = row.Below();
  }
  if (state.epochsLeftCount != 0)
  {
    say(Filled("There is work on this device that it can’t open: {} of the keys it was encrypted with are missing here. {}",
               {std::to_string(state.epochsLeftCount), state.isLookingAtEpochs ? "They are being looked for now."
                                                       : state.isOpen          ? "The recovery key doesn’t open these."
                                                                               : "Open the recovery key to get them back."}),
        BAD);
  }
  else if (state.isOpen && state.isLookingAtEpochs)
  {
    say("What was meant for your lost devices is being opened for this one …", TEXT);
  }

  const std::int32_t inside = _width - 2 * CARD_PADDING;
  const auto draw = [&](const Crypto::Hash256& _key, bool _isRootKey)
  {
    const LockStanding standing = StandingOf(state, _key);
    _maker.Begin({.control = Control::Card, .first = _key}, Units(MARGIN, y, _width, 1), Plain(Drawing::Role::Group, LongWords(_key)));
    const std::size_t ground = _maker.Reserve();
    std::int32_t inner = CARD_PADDING;
    const auto sayInside = [&](std::string_view _words, const TextLook& _look)
    { inner += _maker.Paragraph(_words, CARD_PADDING, inner, inside, _look) + 4; };
    sayInside(LongWords(_key), BOLD);
    if (!_isRootKey)
    {
      sayInside("It is no root key any more. It opens nothing here while a root key that counts has a lock on this device.", QUIET);
    }
    if (standing.isOwn)
    {
      sayInside("Has a lock on this device.", TEXT);
    }
    else if (!standing.brought.empty())
    {
      std::string from;
      for (const Crypto::Hash256& device : standing.brought)
      {
        from += (from.empty() ? "" : ", ") + DeviceWords(_workspace, device);
      }
      sayInside(Filled("Has a lock that came from {}. Whether it opens shows only when it is opened here.", {from}), TEXT);
    }
    else
    {
      sayInside("Has no lock. With this key alone you can’t open your work after losing every device.", BAD);
      if (!state.isOpen)
      {
        sayInside("Open the recovery key with your other root key first. Then lock it for this one too.", TEXT);
      }
    }
    if (standing.isStandIn)
    {
      sayInside("A stand-in from a test takes the place of a security key’s secret here. This lock protects nothing.", BAD);
    }
    inner += 4;
    ButtonRow row(_maker, CARD_PADDING, inner, inside);
    if (!state.isOpen && (standing.isOwn || !standing.brought.empty()))
    {
      row.Add({.control = Control::OpenRecoveryKey, .first = _key}, "Open it with this key …");
    }
    if (state.isOpen && _isRootKey)
    {
      row.Add({.control = Control::LockRecoveryKey, .first = _key}, standing.isOwn ? "Lock it anew …" : "Lock it for this key …",
              standing.isOwn ? ButtonLook::Plain : ButtonLook::Main);
    }
    inner = row.Below() + CARD_PADDING - 8;
    _maker.Resize(_width, inner);
    _maker.FillReserved(ground, Units(0, 0, _width, inner), 10, Palette::CARD);
    _maker.End();
    y += inner + GAP;
  };
  y += 4;
  _maker.Line("YOUR ROOT KEYS", MARGIN, y, _width, SECTION);
  y += 24;
  for (const Crypto::Hash256& key : _workspace.rootKeys)
  {
    draw(key, true);
  }
  std::vector<Crypto::Hash256> others;
  for (const Encoding::ShownLock& lock : state.locks)
  {
    if (!std::ranges::contains(_workspace.rootKeys, lock.rootKey) && !std::ranges::contains(others, lock.rootKey))
    {
      others.push_back(lock.rootKey);
    }
  }
  if (!others.empty())
  {
    _maker.Line("LOCKS OF OTHER KEYS", MARGIN, y, _width, SECTION);
    y += 24;
  }
  for (const Crypto::Hash256& key : others)
  {
    draw(key, false);
  }
  return y;
}

} // namespace Neuron::Views
