// Rules/KeyEpoch.cpp
#include "pch.h"
#include "Rules/KeyEpoch.h"

#include <algorithm>

namespace Neuron::Rules
{

namespace
{

[[nodiscard]] bool IsWithdrawalInForce(const JudgedLog& _view, std::size_t _index) noexcept
{
  const KeyEventKind kind = _view.events[_index].kind;
  const bool isWithdrawal = kind == KeyEventKind::Remove || kind == KeyEventKind::ReplaceRootKey || kind == KeyEventKind::RotateRecoveryKey;
  return isWithdrawal && (_view.standings[_index] == EventStanding::Counts || IsRemovalInForce(_view, _index));
}

} // namespace

std::vector<Crypto::Hash256> WithdrawalsSeen(const JudgedLog& _view)
{
  std::vector<Crypto::Hash256> names;
  for (std::size_t index = 0; index < _view.events.size(); ++index)
  {
    if (IsWithdrawalInForce(_view, index))
    {
      names.push_back(_view.events[index].id);
    }
  }
  return names;
}

bool CitesEveryWithdrawal(const JudgedLog& _view, const EpochRecord& _epoch, std::span<const Crypto::Hash256> _knownHostingExits) noexcept
{
  const LogPosition cited = PositionOf(_view, _epoch.cites);
  for (std::size_t index = 0; index < _view.events.size(); ++index)
  {
    if (IsWithdrawalInForce(_view, index) && !Contains(cited, index))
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
