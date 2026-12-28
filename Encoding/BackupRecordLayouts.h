// Encoding/BackupRecordLayouts.h
//
// The layouts of a backup's records (Encoding/BackupRecords.h), which the object store's answers to the broker carry
// too (Encoding/BackupReading.h).
//
// This header is for the .cpp files of Encoding. Whoever uses a record includes the record's own header.
#pragma once

#include "Encoding/AgentDelegation.h"
#include "Encoding/BackupRecords.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/ServiceLayouts.h"
#include "Encoding/SharedLayouts.h"
#include "Encoding/TaskRegions.h"
#include "Encoding/Token.h"
#include "Encoding/WorkingKeyCertificate.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>
#include <vector>

namespace Neuron::Encoding
{

/// The largest credential of any kind.
inline constexpr std::size_t BACKED_CREDENTIAL_BYTES_MAX = std::max(
  {WORKING_KEY_CERTIFICATE_BYTES_MAX, TOKEN_BYTES_MAX, HOSTING_DECISION_BYTES_MAX, AGENT_DELEGATION_BYTES_MAX, TASK_REGIONS_BYTES_MAX});

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackedCredential>& _credential) noexcept
{
  _archive.Enumerated(_credential.credential.kind);
  _archive.Require(IsCredentialKind(_credential.credential.kind), EncodingFault::UnknownNumber);
  DescribeRecordBytes(_archive, _credential.credential.item, BACKED_CREDENTIAL_BYTES_MAX);
  DescribeRecordBytes(_archive, _credential.credential.signatures, SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackedCredentialList>& _list) noexcept
{
  _archive.List(_list.credentials, 1, BACKUP_LISTED_CREDENTIALS_MAX,
                [&_archive](auto& _place)
                {
                  _archive.Hash(_place.credential);
                  _archive.Hash(_place.record);
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackedLink>& _link) noexcept
{
  _archive.Hash(_link.name);
  _archive.Enumerated(_link.kind);
  // Not as the other enumerations, which begin at 1: this one was a flag.
  std::uint8_t number = std::to_underlying(_link.held);
  _archive.U8(number);
  _archive.Require(number <= std::to_underlying(BackedAs::HeldWithoutContent), EncodingFault::UnknownNumber);
  const auto held = static_cast<BackedAs>(number);
  _archive.Require(held != BackedAs::HeldWithoutContent || _link.kind == LinkKind::Change, EncodingFault::Contradiction);
  if constexpr (!std::is_const_v<std::remove_reference_t<decltype(_link)>>)
  {
    _link.held = held;
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackedChain>& _chain) noexcept
{
  DescribeName(_archive, _chain.device);
  Describe(_archive, _chain.start); // zeros where the stretch begins the chain
  _archive.List(_chain.items, 1, BACKUP_CHAIN_ITEMS, [&_archive](auto& _link) { Describe(_archive, _link); });
  DescribeRecordBytes(_archive, _chain.signatures, SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackedObject>& _object) noexcept
{
  DescribeName(_archive, _object.object);
  DescribeNames(_archive, _object.heads, 1, BACKUP_OBJECT_HEADS_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackedChainEnd>& _end) noexcept
{
  DescribeName(_archive, _end.device);
  DescribeItem(_archive, _end.end);
  _archive.List(_end.stretches, 1, BACKUP_STRETCHES_MAX, [&_archive](auto& _stretch) { DescribeName(_archive, _stretch); });
}

/// Objects with their heads, in ascending order, each once.
template <class Archive>
void DescribeObjects(Archive& _archive, typename Archive::template Field<std::vector<BackedObject>>& _objects) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_objects, 0, BACKUP_OBJECTS_MAX,
                [&_archive, &previous](auto& _object)
                {
                  Describe(_archive, _object);
                  _archive.Require(previous < _object.object, EncodingFault::NotInOrder);
                  previous = _object.object;
                });
}

/// The ends of chains, in ascending order of their devices, each once.
template <class Archive>
void DescribeChainEnds(Archive& _archive, typename Archive::template Field<std::vector<BackedChainEnd>>& _chains) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_chains, 0, BACKUP_CHAINS_MAX,
                [&_archive, &previous](auto& _end)
                {
                  Describe(_archive, _end);
                  _archive.Require(previous < _end.device, EncodingFault::NotInOrder);
                  previous = _end.device;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupManifest>& _manifest) noexcept
{
  DescribeName(_archive, _manifest.device);
  _archive.U64(_manifest.generation);
  _archive.Require(_manifest.generation != 0, EncodingFault::SizeOutOfRange);
  _archive.Optional(_manifest.previous, [&_archive](auto& _previous) { DescribeName(_archive, _previous); });
  _archive.Require((_manifest.generation == 1) == !_manifest.previous.has_value(), EncodingFault::Contradiction);
  _archive.U64(_manifest.place.number);
  _archive.Hash(_manifest.place.previous);
  _archive.Require(_manifest.place.number != 0 && (_manifest.place.number == 1) == IsZero(_manifest.place.previous),
                   EncodingFault::BadLink);
  DescribeTime(_archive, _manifest.takenAtNanoseconds);
  DescribeNames(_archive, _manifest.logFrontier, 1, BACKUP_FRONTIER_MAX);
  _archive.List(_manifest.credentialLists, 0, BACKUP_CREDENTIAL_LISTS_MAX, [&_archive](auto& _list) { DescribeName(_archive, _list); });
  DescribeChainEnds(_archive, _manifest.chains);
  DescribeObjects(_archive, _manifest.objects);
  DescribeNames(_archive, _manifest.lockRecords, 0, BACKUP_LOCK_RECORDS_MAX);
  DescribeNames(_archive, _manifest.suspensionLists, 0, BACKUP_SUSPENSION_LISTS_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackedSuspensions>& _suspensions) noexcept
{
  _archive.List(_suspensions.events, 1, BACKUP_LISTED_SUSPENSIONS_MAX, [&_archive](auto& _event) { Describe(_archive, _event); });
}

} // namespace Neuron::Encoding
