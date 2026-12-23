// BrokerCore/BackupPermits.cpp
#include "pch.h"
#include "BrokerCore/BackupPermits.h"
#include "BrokerCore/SignatureCheck.h"
#include "Encoding/Keys.h"
#include "Rules/KeyEvent.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>
#include <cstddef>

namespace Neuron::BrokerCore
{
namespace
{

/// Whether a switch that the log holds has shown this fallback key, whatever became of that switch.
[[nodiscard]] bool WasFallbackShown(const Rules::JudgedLog& _judged, const Crypto::Hash256& _fallbackKey) noexcept
{
  return std::ranges::any_of(_judged.events, [&_fallbackKey](const Rules::KeyEvent& _event)
                             { return _event.kind == Rules::KeyEventKind::Switch && _event.fallbackKey == _fallbackKey; });
}

/// What a contested identity asks for beside a root key that stands: the fallback key the log has committed to, never
/// shown before, and its signature.
[[nodiscard]] bool HoldsWhileContested(const Rules::JudgedLog& _judged, const Encoding::BackupPermit& _permit,
                                       const Crypto::Hash256& _permitName, const Encoding::GroupSignature* _fallbackSignature) noexcept
{
  if (_fallbackSignature == nullptr || !_permit.fallbackKey)
  {
    return false;
  }
  const auto fallbackName = Encoding::NameOf(*_permit.fallbackKey);
  if (!fallbackName || *fallbackName != _fallbackSignature->keyGroup || *fallbackName != _judged.fallbackCommitment ||
      WasFallbackShown(_judged, *fallbackName))
  {
    return false;
  }
  return CheckGroup(*_permit.fallbackKey, _permitName, *_fallbackSignature) == SignatureVerdict::Holds;
}

} // namespace

const Encoding::BackupPermit* PermitFor(const Encoding::BackupPermit& _permit, const PermitAsked& _asked) noexcept
{
  if (_permit.node != _asked.node || _permit.reader != _asked.reader || _permit.expiresAtNanoseconds <= _permit.issuedAtNanoseconds ||
      _permit.expiresAtNanoseconds - _permit.issuedAtNanoseconds > Encoding::BACKUP_PERMIT_NANOSECONDS_MAX)
  {
    return nullptr;
  }
  return &_permit;
}

PermitVerdict JudgePermit(const KeyLog& _log, const Encoding::BackupPermit& _permit, const PermitAsked& _asked) noexcept
{
  // What costs nothing comes first: the names, then which key is said to have signed.
  const auto signatures = Encoding::ReadSignatureRecord(_asked.signatures);
  const Crypto::Hash256 permitName = Encoding::NameOfBackupPermit(_asked.permit);
  if (PermitFor(_permit, _asked) == nullptr || !signatures || signatures->subject != permitName || signatures->groups.empty() ||
      signatures->groups.size() > 2)
  {
    return PermitVerdict::Unknown;
  }
  const Encoding::GroupSignature* rootSignature = nullptr;
  const Encoding::GroupSignature* fallbackSignature = nullptr;
  for (const Encoding::GroupSignature& group : signatures->groups)
  {
    (_log.FindRootKey(group.keyGroup) != nullptr ? rootSignature : fallbackSignature) = &group;
  }
  if (rootSignature == nullptr || (signatures->groups.size() == 2 && fallbackSignature == nullptr))
  {
    return PermitVerdict::Unknown;
  }
  // Any key that is or was a root key of this log: while the identity is contested the node can't say which of them
  // stands, and has to be able to say that much to the one who holds one.
  const Encoding::KeyGroup& rootKey = *_log.FindRootKey(rootSignature->keyGroup);
  if (!_log.AreAlgorithmsAccepted(rootKey) || CheckGroup(rootKey, permitName, *rootSignature) != SignatureVerdict::Holds)
  {
    return PermitVerdict::Unknown;
  }

  // From here on the machine holds a root key of the identity, of now or of once.
  // A reader may be the device it became. Once that device is removed it is told nothing more, also before its
  // permission ends.
  if (IsRemovedDevice(_log, _asked.reader))
  {
    return PermitVerdict::Unknown;
  }
  if (_asked.nowNanoseconds >= _permit.expiresAtNanoseconds ||
      (_permit.issuedAtNanoseconds > _asked.nowNanoseconds &&
       _permit.issuedAtNanoseconds - _asked.nowNanoseconds > BACKUP_PERMIT_EARLY_NANOSECONDS))
  {
    return PermitVerdict::TimeWrong;
  }
  const Rules::JudgedLog& judged = _log.Judged();
  if (judged.fault != Rules::LogFault::None || !judged.hasInception)
  {
    return PermitVerdict::LogAtFault;
  }
  const bool isStanding = std::ranges::find(judged.rootKeys, rootSignature->keyGroup) != judged.rootKeys.end();
  if (!judged.isContested)
  {
    // A key that was removed is told nothing more than a stranger.
    return isStanding ? PermitVerdict::Taken : PermitVerdict::Unknown;
  }
  return isStanding && HoldsWhileContested(judged, _permit, permitName, fallbackSignature) ? PermitVerdict::Taken
                                                                                           : PermitVerdict::Contested;
}

bool IsRemovedDevice(const KeyLog& _log, const Crypto::Hash256& _machine) noexcept
{
  const Rules::JudgedLog& judged = _log.Judged();
  for (std::size_t index = 0; index < judged.events.size(); ++index)
  {
    const Rules::KeyEvent& event = judged.events[index];
    if (event.kind != Rules::KeyEventKind::Remove || !Rules::IsRemovalInForce(judged, index))
    {
      continue;
    }
    const Encoding::AddDevice* device = _log.FindDevice(event.subject);
    if (device != nullptr && Encoding::NameOf(device->signingKeys).value_or(Crypto::Hash256{}) == _machine)
    {
      return true;
    }
  }
  return false;
}

} // namespace Neuron::BrokerCore
