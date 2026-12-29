// Tools/FixtureCore/WorkspaceMaker.h
//
// The runtime's service of a household that has done something at a screen already, for a test without one: it is the
// product's runtime, and once that has read that this device's workspace is here or that there is none, it says what this
// machine costs, as a person would on the page of the machines. The runtime makes the workspace for that where there is
// none. Until a workspace says what is to be kept at hand, a store lets nothing go (ADR-130).
//
// Only one device of a household runs it before the first sync: two that find no workspace each make one.
#pragma once

#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"
#include "RuntimeServiceCore/RuntimeProgram.h"

namespace Neuron::FixtureCore
{

class WorkspaceMaker final : public Platform::Program
{
public:
  /// The port outlives this.
  explicit WorkspaceMaker(Platform::Port& _port) noexcept;

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

private:
  Platform::Port& m_port;
  RuntimeServiceCore::RuntimeProgram m_runtime;
  bool m_hasAsked = false;
};

} // namespace Neuron::FixtureCore
