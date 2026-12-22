// Rules/KeyEventLists.cpp
#include "pch.h"
#include "Rules/KeyEventLists.h"

#include <algorithm>

namespace Neuron::Rules
{

namespace
{

[[nodiscard]] bool MakesRootKey(const KeyEvent& _event, const Crypto::Hash256& _key) noexcept
{
  if (_event.kind == KeyEventKind::Inception || _event.kind == KeyEventKind::Switch)
  {
    return _event.rootKeys[0] == _key || _event.rootKeys[1] == _key;
  }
  return _event.kind == KeyEventKind::ReplaceRootKey && _event.addedKey == _key;
}

[[nodiscard]] bool Stands(const JudgedLog& _view, std::size_t _index) noexcept
{
  return _view.standings[_index] == EventStanding::Counts || IsRemovalInForce(_view, _index);
}

[[nodiscard]] bool Contains(const std::vector<Crypto::Hash256>& _names, const Crypto::Hash256& _name) noexcept
{
  return std::find(_names.begin(), _names.end(), _name) != _names.end();
}

// The removals and namings of heirs that say who decides for `_device` now: its own, and those of every heir down the
// line. They are what shows that nobody does.
void AddLineOfHeirs(const JudgedLog& _view, const Crypto::Hash256& _device, std::vector<Crypto::Hash256>& _restsOn)
{
  std::vector<Crypto::Hash256> line{_device};
  for (std::size_t place = 0; place < line.size(); ++place)
  {
    for (std::size_t index = 0; index < _view.events.size(); ++index)
    {
      const KeyEvent& held = _view.events[index];
      const bool saysWhoDecides = (held.kind == KeyEventKind::Remove || held.kind == KeyEventKind::NameHeir) && held.subject == line[place];
      if (!saysWhoDecides || !Stands(_view, index))
      {
        continue;
      }
      if (!Contains(_restsOn, held.id))
      {
        _restsOn.push_back(held.id);
      }
      if (held.namesHeir && !Contains(line, held.heir))
      {
        line.push_back(held.heir);
      }
    }
  }
}

// Whether an event of this kind rests on `_on` for something other than a device it names.
[[nodiscard]] bool RestsOn(const KeyEvent& _event, const KeyEvent& _on) noexcept
{
  if (MakesRootKey(_on, _event.signer))
  {
    return true;
  }
  if (_event.kind == KeyEventKind::Switch)
  {
    return (_on.kind == KeyEventKind::Inception || _on.kind == KeyEventKind::Switch) && _on.fallbackCommitment == _event.fallbackKey;
  }
  return _event.kind == KeyEventKind::ReplaceRootKey && MakesRootKey(_on, _event.subject);
}

} // namespace

KeyEventLists ListsFor(const JudgedLog& _view, const KeyEvent& _event, std::span<const Crypto::Hash256> _keeps) noexcept
{
  KeyEventLists lists;
  if (_event.kind == KeyEventKind::Suspend || _event.kind == KeyEventKind::Inception)
  {
    return lists;
  }

  // The devices it names, whether or not their additions are held: it waits for them if they are not.
  const bool namesDevice = _event.kind == KeyEventKind::Remove || _event.kind == KeyEventKind::Lift ||
                           _event.kind == KeyEventKind::AcceptHeld || _event.kind == KeyEventKind::NameHeir;
  if (namesDevice)
  {
    lists.restsOn.push_back(_event.subject);
    if (_event.namesHeir && _event.heir != _event.subject)
    {
      lists.restsOn.push_back(_event.heir);
    }
  }
  if (_event.kind == KeyEventKind::NameHeir)
  {
    AddLineOfHeirs(_view, _event.subject, lists.restsOn);
  }

  bool hasStandingRest = false;
  for (std::size_t index = 0; index < _view.events.size(); ++index)
  {
    hasStandingRest = hasStandingRest || (RestsOn(_event, _view.events[index]) && Stands(_view, index));
  }
  for (std::size_t index = 0; index < _view.events.size(); ++index)
  {
    const KeyEvent& held = _view.events[index];
    if (_view.standings[index] == EventStanding::Incomplete || _view.standings[index] == EventStanding::Surplus)
    {
      continue;
    }
    if (held.kind == KeyEventKind::Suspend)
    {
      if (_event.kind == KeyEventKind::Remove && held.signer == _event.subject &&
          std::find(_keeps.begin(), _keeps.end(), held.id) != _keeps.end())
      {
        lists.keeps.push_back(held.id);
      }
      if ((_event.kind == KeyEventKind::Lift || _event.kind == KeyEventKind::AcceptHeld) && held.subject == _event.subject)
      {
        const auto reach = std::find_if(lists.reaches.begin(), lists.reaches.end(),
                                        [&](const SuspensionReach& _reach) { return _reach.signer == held.signer; });
        if (reach == lists.reaches.end())
        {
          lists.reaches.push_back(SuspensionReach{held.signer, held.number});
        }
        else if (reach->number < held.number)
        {
          reach->number = held.number;
        }
      }
    }
    else if (Contains(lists.restsOn, held.id))
    {
      continue;
    }
    else if (RestsOn(_event, held) && (!hasStandingRest || Stands(_view, index)))
    {
      lists.restsOn.push_back(held.id);
    }
    else
    {
      lists.hadSeen.push_back(held.id);
    }
  }
  return lists;
}

} // namespace Neuron::Rules
