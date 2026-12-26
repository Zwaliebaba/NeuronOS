// Views/LockPage.cpp
//
// The page of a device that is locked (ADR-144). There is nothing else on the screen then: the broker has no key, and
// the runtime that draws this has none either.
#include "pch.h"
#include "Views/WorkspaceView.h"

#include "Views/PageParts.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace Neuron::Views
{

namespace
{

constexpr TextLook WARNING{.sizeUnits = 14, .weight = 700, .color = Palette::DANGER};
constexpr std::string_view MARK = "\xE2\x80\xA2"; // one for each letter that was typed

} // namespace

std::int32_t WorkspaceView::DrawLock(ListMaker& _maker, const ShownLock& _lock, std::int32_t _width) noexcept
{
  using Encoding::DeviceLockKind;
  std::int32_t y = MARGIN + _maker.Paragraph("This device is locked", MARGIN, MARGIN, _width, TITLE) + 8;
  const auto say = [&](std::string_view _words, const TextLook& _look) { y += _maker.Paragraph(_words, MARGIN, y, _width, _look) + 8; };
  const auto has = [&](DeviceLockKind _kind) { return std::ranges::contains(_lock.waysIn, _kind); };
  say("Its keys are under a lock. Until it is opened this device shows none of your work, signs nothing and runs nothing.", TEXT);
  if (_lock.waysIn.empty())
  {
    say("Asking how it is opened …", QUIET);
    return y;
  }
  if (has(DeviceLockKind::StandIn))
  {
    say("This lock is a test’s. It protects nothing: whoever has this machine’s disk opens it.", WARNING);
  }
  if (FirstTypedWay(_lock))
  {
    // What was typed is in no field and in no list: the picture has a mark for each letter.
    TextField shown;
    for (std::size_t letter = 0; letter < m_typedForLock.LetterCount(); ++letter)
    {
      shown.text += MARK;
    }
    shown.caret = static_cast<std::uint32_t>(shown.text.size());
    shown.anchor = shown.caret;
    _maker.Field({.control = Control::LockPinField}, shown, "The PIN of this device", Units(MARGIN, y, std::min(_width, 320), FIELD_UNITS));
    y += FIELD_UNITS + 8;
    if (_lock.isAsked)
    {
      // While the security key is asked, nothing that is typed here is tried, and the page says so further down.
      if (!_lock.isSecurityKeyAsked)
      {
        say("Opening it …", QUIET);
      }
    }
    else
    {
      ButtonRow row(_maker, MARGIN, y, _width);
      if (has(DeviceLockKind::StandIn))
      {
        row.Add({.control = Control::Unlock, .number = static_cast<std::uint32_t>(DeviceLockKind::StandIn)}, "Unlock", ButtonLook::Main);
      }
      y = row.Below() + 4;
    }
  }
  if (has(DeviceLockKind::SecurityKeyAfterPin))
  {
    // The broker asks the security key itself, and neither this page nor the runtime sees what it gives (ADR-146). Its
    // PIN is typed into Windows's own window and never here.
    say(FirstTypedWay(_lock) || has(DeviceLockKind::PinAndChip) ? "It also opens with a root security key and that key’s PIN."
                                                                : "It opens with a root security key and that key’s PIN.",
        TEXT);
    if (_lock.isSecurityKeyAsked)
    {
      say("Asking the security key … Windows shows a window for it: plug the key in, type the key’s PIN there and touch the key.", QUIET);
    }
    else if (!_lock.isAsked)
    {
      ButtonRow row(_maker, MARGIN, y, _width);
      row.Add({.control = Control::Unlock, .number = static_cast<std::uint32_t>(DeviceLockKind::SecurityKeyAfterPin)},
              "Unlock with a security key", FirstTypedWay(_lock) ? ButtonLook::Plain : ButtonLook::Main);
      y = row.Below() + 4;
    }
  }
  // The chip is asked by a process of its own, which this build doesn't have yet.
  if (has(DeviceLockKind::PinAndChip))
  {
    say("It also opens with its PIN and this machine’s security chip. This version can’t ask the chip yet.", QUIET);
  }
  if (has(DeviceLockKind::PinAndChip) && !has(DeviceLockKind::SecurityKeyAfterPin))
  {
    say("No root security key opens this lock. If you forget the PIN, this device is at its end: it is removed and added again, and what "
        "only it held is lost.",
        TEXT);
  }
  if (has(DeviceLockKind::ByItself) && !FirstTypedWay(_lock))
  {
    say("It opens by itself when it starts. That it shows this page means that it could not.", TEXT);
  }
  return y;
}

bool WorkspaceView::ActOnLock(const Target& _target) noexcept
{
  switch (_target.control)
  {
  case Control::Unlock:
    if (static_cast<Encoding::DeviceLockKind>(_target.number) == Encoding::DeviceLockKind::SecurityKeyAfterPin)
    {
      // Nothing that was typed here goes with it: the PIN of a security key is Windows's to ask for.
      m_typedForLock.Wipe();
      m_wish = UnlockWish{.kind = Encoding::DeviceLockKind::SecurityKeyAfterPin, .typed = {}};
      return true;
    }
    if (m_typedForLock.View().size() < Encoding::LOCK_TYPED_BYTES_MIN)
    {
      Say("A PIN has six digits or more.", true);
      Focus({.control = Control::LockPinField});
      return true;
    }
    // Moving it wipes it here.
    m_wish = UnlockWish{.kind = static_cast<Encoding::DeviceLockKind>(_target.number), .typed = std::move(m_typedForLock)};
    Focus({.control = Control::LockPinField});
    return true;
  case Control::LockNow:
    m_wish = LockWish{};
    return true;
  default:
    return false;
  }
}

} // namespace Neuron::Views
