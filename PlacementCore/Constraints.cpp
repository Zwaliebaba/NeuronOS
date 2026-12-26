// PlacementCore/Constraints.cpp
#include "pch.h"
#include "PlacementCore/Constraints.h"

#include <algorithm>

namespace Neuron::PlacementCore
{

using Encoding::DeviceRole;
using Encoding::Fact;

bool MaySeeWhatIsSensitive(const Encoding::WorkNeeds& _needs, const Encoding::PlacementCandidate& _machine) noexcept
{
  if (_needs.isSensitive == Fact::No)
  {
    return true;
  }
  const Encoding::HostCandidate& host = _machine.host;
  return _machine.isYours == Fact::Yes && (host.role == DeviceRole::Home || host.role == DeviceRole::Cache ||
                                           (host.role == DeviceRole::Node && host.nodePlace == Encoding::NodePlace::OnPremises));
}

bool IsInAnAllowedRegion(const Encoding::WorkNeeds& _needs, const Encoding::PlacementCandidate& _machine) noexcept
{
  if (_needs.isRegionLimited == Fact::No)
  {
    return true;
  }
  return _needs.isRegionLimited == Fact::Yes && _machine.measured.region &&
         std::ranges::contains(_needs.regions, *_machine.measured.region);
}

bool ReachesTheObjects(const Encoding::PlacementCandidate& _machine) noexcept
{
  return _machine.reachesObjects == Fact::Yes;
}

bool IsClearedForTheObjects(const Encoding::PlacementCandidate& _machine) noexcept
{
  if (_machine.isYours != Fact::Yes)
  {
    return _machine.isCleared == Fact::Yes;
  }
  const DeviceRole role = _machine.host.role;
  return role == DeviceRole::Home || role == DeviceRole::Cache || (role == DeviceRole::Node && _machine.isCleared == Fact::Yes);
}

bool HasTheHardware(const Encoding::WorkNeeds& _needs, const Encoding::PlacementCandidate& _machine) noexcept
{
  const bool hasEveryKind = std::ranges::all_of(_needs.hardware, [&_machine](Encoding::HardwareKind _kind)
                                                { return std::ranges::contains(_machine.measured.hardware, _kind); });
  const bool hasMemory = _needs.memoryBytes == 0 || _machine.measured.memoryBytes.value_or(0) >= _needs.memoryBytes;
  return hasEveryKind && hasMemory;
}

bool HasTheCapabilities(const Encoding::PlacementCandidate& _machine) noexcept
{
  return _machine.hasCapabilities == Fact::Yes;
}

std::vector<Encoding::PlacementConstraint> FailedConstraints(const Encoding::WorkNeeds& _needs,
                                                             const Encoding::PlacementCandidate& _machine) noexcept
{
  using enum Encoding::PlacementConstraint;
  std::vector<Encoding::PlacementConstraint> failed;
  const auto judge = [&failed](bool _holds, Encoding::PlacementConstraint _constraint)
  {
    if (!_holds)
    {
      failed.push_back(_constraint);
    }
  };
  judge(MaySeeWhatIsSensitive(_needs, _machine), Sensitivity);
  judge(IsInAnAllowedRegion(_needs, _machine), Region);
  judge(ReachesTheObjects(_machine), Reach);
  judge(IsClearedForTheObjects(_machine), Clearance);
  judge(HasTheHardware(_needs, _machine), Hardware);
  judge(HasTheCapabilities(_machine), Capabilities);
  return failed;
}

} // namespace Neuron::PlacementCore
