// RuntimeServiceCore/DeviceAdding.cpp
#include "pch.h"
#include "RuntimeServiceCore/DeviceAdding.h"

#include <algorithm>
#include <utility>

namespace Neuron::RuntimeServiceCore
{
namespace
{

using Views::PairingStep;

constexpr std::uint64_t AGAIN_NANOSECONDS = 1'000'000'000;
/// The broker's own five minutes began a little earlier, so what is shown is never good for longer than it says.
constexpr std::uint64_t OPEN_NANOSECONDS = 300'000'000'000;

[[nodiscard]] PairingStep StepOf(const std::optional<Encoding::AdmittedKeys>& _admitted) noexcept
{
  if (!_admitted)
  {
    return PairingStep::Ended;
  }
  switch (_admitted->standing)
  {
  case Encoding::KeysStanding::New:
    return PairingStep::Matches;
  case Encoding::KeysStanding::Yours:
    // A pairing before this one may have ended between the signature and the second number. Only that is left.
    return PairingStep::Added;
  case Encoding::KeysStanding::Suspended:
    return PairingStep::Suspended;
  case Encoding::KeysStanding::Removed:
    break;
  }
  return PairingStep::Removed;
}

} // namespace

DeviceAdding::DeviceAdding(Host _host) noexcept
  : m_host(std::move(_host))
{
}

const std::optional<Views::ShownPairing>& DeviceAdding::Shown() const noexcept
{
  return m_shown;
}

void DeviceAdding::Open() noexcept
{
  End();
  m_host.ask(Encoding::AskOpenPairing{},
             [this, count = m_count](const Encoding::OwnerAnswer& _answer, const Encoding::PairingResult* _result)
             {
               const auto* open = _result != nullptr ? std::get_if<Encoding::PairingIsOpen>(_result) : nullptr;
               if (open == nullptr)
               {
                 m_host.sayRefused(_answer);
               }
               else if (count == m_count)
               {
                 m_shown = Views::ShownPairing{.number = open->number, .admitted = {}};
                 m_endsAtNanoseconds = m_host.nowNanoseconds() + OPEN_NANOSECONDS;
                 m_host.onChanged();
               }
             });
}

void DeviceAdding::TypeCode(std::uint32_t _code) noexcept
{
  if (m_shown && m_shown->step == PairingStep::Number)
  {
    m_code = _code;
    Compare();
  }
}

void DeviceAdding::Compare() noexcept
{
  m_atNanoseconds = 0;
  m_host.ask(Encoding::AskTypeCode{.code = m_code},
             [this, count = m_count](const Encoding::OwnerAnswer& _answer, const Encoding::PairingResult* _result)
             {
               if (count != m_count || !m_shown)
               {
                 return;
               }
               const auto* typed = _result != nullptr ? std::get_if<Encoding::CodeTyped>(_result) : nullptr;
               if (typed == nullptr)
               {
                 m_host.sayRefused(_answer);
                 SetStep(PairingStep::Number);
                 return;
               }
               switch (typed->verdict)
               {
               case Encoding::CodeVerdict::Matches:
                 m_shown->admitted = typed->admitted;
                 SetStep(StepOf(typed->admitted));
                 return;
               case Encoding::CodeVerdict::Mismatch:
                 m_host.sayWrong("That code doesn’t match. Look again at the new machine. If it is typed right, something else asked in "
                                 "its place: stop.");
                 SetStep(PairingStep::Number);
                 return;
               case Encoding::CodeVerdict::Waiting:
                 SetStep(PairingStep::Waiting);
                 m_atNanoseconds = m_host.nowNanoseconds() + AGAIN_NANOSECONDS;
                 return;
               case Encoding::CodeVerdict::Ended:
                 SetStep(PairingStep::Ended);
                 return;
               }
             });
}

const Encoding::AdmittedKeys* DeviceAdding::KeysToAdd() const noexcept
{
  return m_shown && m_shown->step == PairingStep::Matches && m_shown->admitted ? &*m_shown->admitted : nullptr;
}

void DeviceAdding::OnAdded(std::uint32_t _confirmation) noexcept
{
  if (const Encoding::AdmittedKeys* keys = KeysToAdd(); keys != nullptr && keys->confirmation == _confirmation)
  {
    SetStep(PairingStep::Added);
  }
}

void DeviceAdding::End() noexcept
{
  ++m_count;
  m_atNanoseconds = 0;
  m_endsAtNanoseconds = 0;
  if (m_shown)
  {
    m_shown.reset();
    m_host.onChanged();
  }
}

void DeviceAdding::SetStep(PairingStep _step) noexcept
{
  if (m_shown && m_shown->step != _step)
  {
    m_shown->step = _step;
    if (_step != PairingStep::Number && _step != PairingStep::Waiting && _step != PairingStep::Matches)
    {
      m_atNanoseconds = 0;
      m_endsAtNanoseconds = 0;
    }
    m_host.onChanged();
  }
}

void DeviceAdding::OnTime() noexcept
{
  const std::uint64_t now = m_host.nowNanoseconds();
  if (m_endsAtNanoseconds != 0 && m_endsAtNanoseconds <= now)
  {
    SetStep(PairingStep::Ended);
  }
  if (m_atNanoseconds != 0 && m_atNanoseconds <= now)
  {
    Compare();
  }
}

std::uint64_t DeviceAdding::NextNanoseconds() const noexcept
{
  return m_atNanoseconds == 0       ? m_endsAtNanoseconds
         : m_endsAtNanoseconds == 0 ? m_atNanoseconds
                                    : std::min(m_atNanoseconds, m_endsAtNanoseconds);
}

} // namespace Neuron::RuntimeServiceCore
