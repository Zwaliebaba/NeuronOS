// Rules/Admission.cpp
#include "pch.h"
#include "Rules/Admission.h"

namespace Neuron::Rules
{

namespace
{

// The item of the chain with this number and hash. A hash covers the hash before it, so two entries with one number
// and one hash say the same; if made-up input says otherwise, the lower `previous` is taken, whatever the order.
[[nodiscard]] const ChainItem* FindItem(std::span<const ChainItem> _chain, const ChainLink& _link) noexcept
{
  const ChainItem* found = nullptr;
  for (const ChainItem& item : _chain)
  {
    if (item.number == _link.number && item.hash == _link.hash && (found == nullptr || item.previous < found->previous))
    {
      found = &item;
    }
  }
  return found;
}

// Three answers gathered into one: one No decides, and otherwise one NotHeld leaves it open.
struct Verdict
{
  bool hasFailed = false;
  bool hasOpen = false;
};

} // namespace

Below IsAtOrBelow(std::span<const ChainItem> _chain, const ChainLink& _item, const ChainLink& _link) noexcept
{
  if (_item.number == 0 || _item.number > _link.number)
  {
    return Below::No;
  }
  ChainLink current = _link;
  while (current.number > _item.number)
  {
    const ChainItem* held = FindItem(_chain, current);
    if (held == nullptr)
    {
      return Below::NotHeld;
    }
    current.number -= 1;
    current.hash = held->previous;
  }
  return current.hash == _item.hash ? Below::Yes : Below::No;
}

Admission Admit(const JudgedLog& _log, std::span<const ChainItem> _chain, const SignedItem& _item) noexcept
{
  const std::size_t added = FindEvent(_log, _item.device);
  if (added == NO_EVENT || _log.standings[added] == EventStanding::Incomplete)
  {
    return Admission::Undecided;
  }
  if (_log.events[added].kind != KeyEventKind::AddDevice || _log.standings[added] != EventStanding::Counts)
  {
    return Admission::Refused;
  }
  const LogPosition cited = PositionOf(_log, _item.cites);
  if (!cited.isKnown)
  {
    return Admission::Undecided;
  }
  if (!Contains(cited, added))
  {
    return Admission::Refused;
  }
  const LogPosition certified = PositionOf(_log, _item.keyCertifiedAt);

  Verdict verdict;
  for (std::size_t index = 0; index < _log.events.size(); ++index)
  {
    const KeyEvent& source = _log.events[index];
    const bool isCut = source.kind == KeyEventKind::Suspend || source.kind == KeyEventKind::Remove;
    const bool isInForce = _log.standings[index] == EventStanding::Counts || IsRemovalInForce(_log, index);
    if (!isCut || !isInForce || source.subject != _item.device)
    {
      continue;
    }
    // A device that cites its own removal knew it was no longer yours.
    if (source.kind == KeyEventKind::Remove && _log.standings[index] == EventStanding::Counts && Contains(cited, index))
    {
      return Admission::Refused;
    }

    // The cut itself, and then every root-signed event that had seen this cut and accepts more: a lift, for a
    // suspension, and an acceptance of held work, for either.
    Below best = IsAtOrBelow(_chain, _item.link, source.link);
    for (std::size_t later = 0; later < _log.events.size() && best != Below::Yes; ++later)
    {
      const KeyEvent& accepting = _log.events[later];
      if (_log.standings[later] != EventStanding::Counts || accepting.subject != _item.device || !HasSeen(_log, later, index))
      {
        continue;
      }
      Below accepted = Below::No;
      if (accepting.kind == KeyEventKind::AcceptHeld ||
          (accepting.kind == KeyEventKind::Lift && accepting.accepts == LiftAccepts::UpToLink))
      {
        accepted = IsAtOrBelow(_chain, _item.link, accepting.link);
      }
      if (accepting.kind == KeyEventKind::Lift && source.kind == KeyEventKind::Suspend)
      {
        // Everything the device signed while it was suspended, or else its work from the first item that cites a
        // position containing the lift and was made under a working key certified after it.
        if (accepting.accepts == LiftAccepts::Everything || (Contains(cited, later) && Contains(certified, later)))
        {
          accepted = Below::Yes;
        }
      }
      if (accepted == Below::Yes || (accepted == Below::NotHeld && best == Below::No))
      {
        best = accepted;
      }
    }
    verdict.hasFailed = verdict.hasFailed || best == Below::No;
    verdict.hasOpen = verdict.hasOpen || best == Below::NotHeld;
  }
  if (verdict.hasFailed)
  {
    return Admission::Held;
  }
  return verdict.hasOpen ? Admission::Undecided : Admission::Admitted;
}

} // namespace Neuron::Rules
