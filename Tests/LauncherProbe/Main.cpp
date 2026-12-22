// Tests/LauncherProbe/Main.cpp
//
// The stand-in as a program: LauncherCoreTests starts a real installation of it through the launcher and the real port,
// under the names of the plan it gives the launcher (ADR-056). It is never shipped.
#include "pch.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"
#include "Tests/LauncherProbe/StandInService.h"

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return static_cast<int>(Neuron::LauncherProbe::MISUSED_STATUS);
  }
  Neuron::LauncherProbe::StandInService service(**port);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, service));
}
