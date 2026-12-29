// Tools/FixtureCore/WorkspaceMaker.cpp
#include "pch.h"
#include "Tools/FixtureCore/WorkspaceMaker.h"
#include "Views/ShownWorkspace.h"
#include "WorkspaceCore/MergeDocument.h"
#include "WorkspaceCore/Machines.h"

#include <algorithm>
#include <utility>

namespace Neuron::FixtureCore
{

WorkspaceMaker::WorkspaceMaker(Platform::Port& _port) noexcept
  : m_port(_port),
    m_runtime(_port)
{
}

Platform::NextTurn WorkspaceMaker::Start() noexcept
{
  return m_runtime.Start();
}

Platform::NextTurn WorkspaceMaker::OnEvent(const Platform::Event& _event) noexcept
{
  Platform::NextTurn next = m_runtime.OnEvent(_event);
  const Views::ShownWorkspace& shown = m_runtime.Workspace().Shown();
  if (m_hasAsked || next.exitStatus || !shown.isLoaded)
  {
    return next;
  }
  const auto self = std::ranges::find(shown.devices, true, &Views::ShownDevice::isThisDevice);
  WorkspaceCore::Edit edit;
  if (self == shown.devices.end() || !WorkspaceCore::SetCost(edit, self->device, 0))
  {
    return next;
  }
  m_hasAsked = true;
  m_runtime.Workspace().DescribeMachines(
    std::move(edit), {.monotonicNanoseconds = m_port.MonotonicNanoseconds(), .wallNanoseconds = m_port.WallClockNanoseconds()});
  // The runtime carries it out with its next event, so that one comes at once.
  next.deadlineNanoseconds = std::min(next.deadlineNanoseconds, m_port.MonotonicNanoseconds());
  return next;
}

} // namespace Neuron::FixtureCore
