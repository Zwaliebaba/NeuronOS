// Tools/StandIn/Main.cpp
//
// The test program that stands in the runtime's place in the two-machine test (Tools/FixtureCore/StandInProgram.h).
// The test package holds it under the runtime's name, beside the other programs, so the launcher starts it confined as
// it starts the runtime. It is in no installation of NeuronCore.
#include "pch.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"
#include "Tools/FixtureCore/StandInProgram.h"

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return static_cast<int>(Neuron::FixtureCore::StandInExit::BadStart);
  }
  Neuron::FixtureCore::StandInProgram program(**port);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, program));
}
