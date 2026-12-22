// BrokerCore/IdentityView.h
//
// The count of the broker's views of your identity, and telling the runtime of each new one (ADR-050, ADR-111). Whatever
// the runtime found under a view it asks again once it has been told of a later one, so this is how a suspension or an
// expiry reaches the handles that are open.
#pragma once

#include "BrokerCore/Neighbor.h"

#include <cstdint>

namespace Neuron::BrokerCore
{

class IdentityView
{
public:
  /// The runtime outlives the view.
  explicit IdentityView(Neighbor& _runtime) noexcept;

  [[nodiscard]] std::uint64_t Number() const noexcept;

  /// Something that a check looks at has changed.
  void Bump() noexcept;

  /// Tells the runtime of the latest view, one message at a time: the views between would say no more.
  void Turn() noexcept;
  [[nodiscard]] bool IsDue() const noexcept;

private:
  Neighbor& m_runtime;
  std::uint64_t m_number = 1;
  std::uint64_t m_told = 1; // there is nothing to tell of the first: nobody asked before it
  bool m_isTelling = false;
};

} // namespace Neuron::BrokerCore
