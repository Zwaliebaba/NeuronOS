// Tools/WorkspaceRuntime/Main.cpp
//
// The runtime's service that makes the household's workspace by itself, where the product's waits for a person at a screen
// (Tools/FixtureCore/WorkspaceMaker.h). For the run with short days (Design/Demonstrator.md): the test package holds it
// under the runtime's name, for the first machine alone. It is in no installation of NeuronCore.
#include "pch.h"

#include "Platform/OpenPort.h"
#include "Platform/Program.h"
#include "RuntimeServiceCore/RuntimeProgram.h"
#include "Tools/FixtureCore/WorkspaceMaker.h"

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return static_cast<int>(Neuron::RuntimeServiceCore::RuntimeExit::BadStart);
  }
  [[maybe_unused]] const auto written =
    (*port)->WriteLine("TEST RUNTIME: it makes the workspace by itself, and says that this machine costs nothing.");
  Neuron::FixtureCore::WorkspaceMaker program(**port);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, program));
}
