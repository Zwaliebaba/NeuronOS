// ObjectStoreCore/StoreAnswers.h
//
// What the object store does for each call of the identity broker and of the runtime (Encoding/BrokerStoreCalls.h,
// Encoding/RuntimeStoreCalls.h). An answer is made from everything taken so far, durable or not, and is only to be
// given once that is durable.
#pragma once

#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "ObjectStoreCore/ItemReading.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "ObjectStoreCore/StoreSync.h"

#include <cstddef>
#include <cstdint>

namespace Neuron::ObjectStoreCore
{

/// How much of a list goes in one answer, except that there is always at least one of it.
inline constexpr std::size_t ANSWER_PART_BYTES_MAX = std::size_t{1} << 20u;

/// Whether an item the runtime asks for is in this store.
[[nodiscard]] bool IsHere(const StoreIndex& _index, const Encoding::ReadItem& _wanted) noexcept;

/// What a request brings to be stored is taken out of it.
/// What is about the other devices' stores is sync's to answer, and sync is told of a commit they are to hear of.
///
/// An answer that carries stored items is made from `_reading`. While that lacks something the answer is none: nothing was
/// changed, the request is as it was, and it is asked again once what is lacking has been read. A request that changes
/// anything never lacks anything.
[[nodiscard]] Encoding::BrokerToStoreAnswer AnswerBroker(ObjectStorage& _storage, StoreSync& _sync, Encoding::BrokerToStore& _request,
                                                         ItemReading& _reading, std::uint64_t _nowNanoseconds) noexcept;
[[nodiscard]] Encoding::RuntimeToStoreAnswer AnswerRuntime(ObjectStorage& _storage, StoreSync& _sync, Encoding::RuntimeToStore& _request,
                                                           ItemReading& _reading, std::uint64_t _nowNanoseconds) noexcept;

} // namespace Neuron::ObjectStoreCore
