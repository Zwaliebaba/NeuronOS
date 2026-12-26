// RuntimeServiceCore/ResultCheck.h
//
// Running a component again on what another machine says it ran it on, to see whether it gives the same (ADR-092).
//
// THE COMPONENT REACHES NOTHING HERE. Each of its imports leads to the record of what it was answered there. A call that
// is not the next one of the record ends the check, so no object, no other instance, no console, no clock and no random
// number is behind any handle, and nothing it does has an effect.
#pragma once

#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/RuntimeInstanceCalls.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace Neuron::RuntimeServiceCore
{

class ResultCheck
{
public:
  /// None where a component of this shape can give no such result at all, since it exports no such operation. Whether the
  /// component is of that shape, or a component at all, the instance finds out before anything runs, and never the runtime,
  /// which holds the content keys (ADR-142).
  [[nodiscard]] static std::optional<ResultCheck> Make(Encoding::CheckResult _asked) noexcept;

  /// The one member of the instance that runs it. Asked for once, before the entry.
  [[nodiscard]] Encoding::StartInstance TakeStart() noexcept;
  [[nodiscard]] Encoding::EnterInstance Entry() const noexcept;

  /// What the record answers a call, or none where the call is not the next one of the record.
  [[nodiscard]] std::optional<Encoding::InstanceToRuntimeAnswer> Answer(const Encoding::CallOut& _call) noexcept;

  /// Whether the run gave what the machine says it gave, and used all of the record.
  [[nodiscard]] bool IsSame(const Encoding::InstanceEntered& _entered) const noexcept;

private:
  ResultCheck() = default;

  Encoding::CheckResult m_asked;
  Encoding::StartInstance m_start;
  std::uint32_t m_interfaceIndex = 0;
  std::size_t m_nextAnswer = 0;
};

} // namespace Neuron::RuntimeServiceCore
