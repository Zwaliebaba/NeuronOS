// ObjectStoreCore/StoreAnswers.h
//
// What the object store does for each call of the identity broker and of the runtime (Encoding/BrokerStoreCalls.h,
// Encoding/RuntimeStoreCalls.h). An answer is made from everything taken so far, durable or not, and is only to be
// given once that is durable.
#pragma once

#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "ObjectStoreCore/ObjectStorage.h"

#include <cstddef>

namespace Neuron::ObjectStoreCore
{

/// How much of a list goes in one answer, except that there is always at least one of it.
inline constexpr std::size_t ANSWER_PART_BYTES_MAX = std::size_t{1} << 20u;

/// What a request brings to be stored is taken out of it.
[[nodiscard]] Encoding::BrokerToStoreAnswer AnswerBroker(ObjectStorage& _storage, Encoding::BrokerToStore& _request) noexcept;
[[nodiscard]] Encoding::RuntimeToStoreAnswer AnswerRuntime(ObjectStorage& _storage, Encoding::RuntimeToStore& _request) noexcept;

} // namespace Neuron::ObjectStoreCore
