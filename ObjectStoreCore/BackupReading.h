// ObjectStoreCore/BackupReading.h
//
// What the object store says it holds when its device's broker backs up (ADR-083; Encoding/BackupReading.h): the
// credentials, each device's signing chain, each object's changes and heads, and the names of all items, in parts, and
// an item's bytes in pieces. It reads the index and changes nothing.
#pragma once

#include "Encoding/BackupReading.h"
#include "ObjectStoreCore/ItemReading.h"
#include "ObjectStoreCore/StoreAnswers.h"
#include "ObjectStoreCore/StoreIndex.h"

#include <cstddef>

namespace Neuron::ObjectStoreCore
{

/// The answer to one question. A part holds about `_partBytesMax` of records and names, and always something. A piece of an item is made from `_reading`, and is of no use while that lacks something:
/// the question is asked again then, as every read of an item is (ObjectStoreCore/StoreAnswers.h).
[[nodiscard]] Encoding::BackupAnswer AnswerForBackup(const StoreIndex& _index, const Encoding::BackupQuestion& _question,
                                                     ItemReading& _reading,
                                                     std::size_t _partBytesMax = ANSWER_PART_BYTES_MAX) noexcept;

} // namespace Neuron::ObjectStoreCore
