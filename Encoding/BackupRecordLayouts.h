// Encoding/BackupRecordLayouts.h
//
// The layouts of a backup's records (Encoding/BackupRecords.h), which the object store's answers to the broker carry
// too (Encoding/BackupReading.h).
//
// This header is for the .cpp files of Encoding. Whoever uses a record includes the record's own header.
#pragma once

#include "Encoding/BackupRecords.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/ServiceLayouts.h"
#include "Encoding/SharedLayouts.h"
#include "Encoding/Token.h"
#include "Encoding/WorkingKeyCertificate.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Neuron::Encoding
{

/// The largest credential of any kind.
inline constexpr std::size_t BACKED_CREDENTIAL_BYTES_MAX =
  std::max({WORKING_KEY_CERTIFICATE_BYTES_MAX, TOKEN_BYTES_MAX, HOSTING_DECISION_BYTES_MAX});

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackedChange>& _change) noexcept
{
  DescribeRecordBytes(_archive, _change.change, CHANGE_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackedCredential>& _credential) noexcept
{
  _archive.Enumerated(_credential.credential.kind);
  DescribeRecordBytes(_archive, _credential.credential.item, BACKED_CREDENTIAL_BYTES_MAX);
  DescribeRecordBytes(_archive, _credential.credential.signatures, SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackedChain>& _chain) noexcept
{
  DescribeName(_archive, _chain.device);
  Describe(_archive, _chain.stretch);
  _archive.Require(!_chain.stretch.items.empty() && _chain.stretch.items.size() <= BACKUP_CHAIN_ITEMS, EncodingFault::SizeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackedSignatures>& _signatures) noexcept
{
  DescribeName(_archive, _signatures.device);
  DescribeItem(_archive, _signatures.link);
  DescribeRecordBytes(_archive, _signatures.signatures, SIGNATURE_RECORD_BYTES_MAX);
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
  DescribeChainEnds(_archive, _manifest.chains);
  DescribeObjects(_archive, _manifest.objects);
}

} // namespace Neuron::Encoding
