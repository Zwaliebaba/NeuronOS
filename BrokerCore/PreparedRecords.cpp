// BrokerCore/PreparedRecords.cpp
#include "pch.h"

#include "BrokerCore/PreparedRecords.h"

#include "Crypto/HashKind.h"
#include "Encoding/BackupMessages.h"

#include <algorithm>

namespace Neuron::BrokerCore
{

Crypto::Hash256 NameToSign(Encoding::RootKeySigns _kind, std::span<const std::uint8_t> _record) noexcept
{
  switch (_kind)
  {
  case Encoding::RootKeySigns::Approval:
    return Crypto::HashOf(Crypto::HashKind::Approval, _record);
  case Encoding::RootKeySigns::BackupPermit:
    return Encoding::NameOfBackupPermit(_record);
  case Encoding::RootKeySigns::KeyEvent:
    break;
  }
  return Crypto::HashOf(Crypto::HashKind::KeyEvent, _record);
}

void PreparedRecords::Note(Encoding::RootKeySigns _kind, const Crypto::Hash256& _rootKey, std::span<const std::uint8_t> _record) noexcept
{
  const Prepared prepared{.rootKey = _rootKey, .name = NameToSign(_kind, _record)};
  std::erase(m_records, prepared); // the same again is the latest now
  m_records.push_back(prepared);
  if (m_records.size() > PREPARED_RECORDS_MAX)
  {
    m_records.pop_front();
  }
}

bool PreparedRecords::Has(Encoding::RootKeySigns _kind, const Crypto::Hash256& _rootKey,
                          std::span<const std::uint8_t> _record) const noexcept
{
  return std::ranges::contains(m_records, Prepared{.rootKey = _rootKey, .name = NameToSign(_kind, _record)});
}

} // namespace Neuron::BrokerCore
