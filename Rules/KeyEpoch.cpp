// Rules/KeyEpoch.cpp
#include "pch.h"
#include "Rules/KeyEpoch.h"

#include <algorithm>

namespace Neuron::Rules
{

bool CitesEveryWithdrawal(const JudgedLog& _view, const EpochRecord& _epoch, std::span<const Crypto::Hash256> _knownHostingExits) noexcept
{
  const LogPosition cited = PositionOf(_view, _epoch.cites);
  if (!cited.isKnown)
  {
    return false;
  }
  for (std::size_t index = 0; index < _view.events.size(); ++index)
  {
    const KeyEventKind kind = _view.events[index].kind;
    const bool isWithdrawal =
      kind == KeyEventKind::Remove || kind == KeyEventKind::ReplaceRootKey || kind == KeyEventKind::RotateRecoveryKey;
    const bool isInForce = _view.standings[index] == EventStanding::Counts || IsRemovalInForce(_view, index);
    if (isWithdrawal && isInForce && !Contains(cited, index))
    {
      return false;
    }
  }
  return std::all_of(_knownHostingExits.begin(), _knownHostingExits.end(), [&](const Crypto::Hash256& _exit)
                     { return std::find(_epoch.hostingExits.begin(), _epoch.hostingExits.end(), _exit) != _epoch.hostingExits.end(); });
}

bool EveryReaderStands(const JudgedLog& _view, const EpochRecord& _epoch) noexcept
{
  return std::all_of(_epoch.readers.begin(), _epoch.readers.end(),
                     [&](const Crypto::Hash256& _reader)
                     {
                       const DeviceStanding standing = StandingOf(_view, _reader);
                       return standing.isYours && !standing.isRemoved;
                     });
}

bool MayWriteUnder(const JudgedLog& _view, const EpochRecord& _epoch, std::span<const Crypto::Hash256> _knownHostingExits) noexcept
{
  return CitesEveryWithdrawal(_view, _epoch, _knownHostingExits) && EveryReaderStands(_view, _epoch);
}

} // namespace Neuron::Rules
