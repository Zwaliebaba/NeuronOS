// BrokerCore/IdentityView.cpp
#include "pch.h"
#include "BrokerCore/IdentityView.h"
#include "Encoding/RuntimeBrokerCalls.h"

#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

constexpr std::uint32_t TAKEN_ANSWER_BYTES_MAX = 256;

} // namespace

IdentityView::IdentityView(Neighbor& _runtime) noexcept
  : m_runtime(_runtime)
{
}

std::uint64_t IdentityView::Number() const noexcept
{
  return m_number;
}

void IdentityView::Bump() noexcept
{
  ++m_number;
}

bool IdentityView::IsDue() const noexcept
{
  return m_told != m_number && !m_isTelling && !m_runtime.IsClosed();
}

void IdentityView::Turn() noexcept
{
  if (!IsDue())
  {
    return;
  }
  auto record = Encoding::WriteBrokerToRuntime(Encoding::ViewChanged{m_number});
  m_isTelling = true;
  m_runtime.Call(std::move(record).value_or(std::vector<std::uint8_t>{}), TAKEN_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
                 [this, told = m_number](CallResult&& _result)
                 {
                   m_isTelling = false;
                   // A runtime that was too busy for it is told again, since it must not go on under the old view.
                   if (std::holds_alternative<std::vector<std::uint8_t>>(_result))
                   {
                     m_told = told;
                   }
                 });
}

} // namespace Neuron::BrokerCore
