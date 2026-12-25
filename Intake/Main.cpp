// Intake/Main.cpp
//
// The process that takes a stranger's package apart: it opens its port and runs IntakeCore's program on it (ADR-142).
#include "pch.h"
#include "IntakeCore/IntakeProgram.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return static_cast<int>(Neuron::IntakeCore::IntakeExit::Failed);
  }
  Neuron::IntakeCore::IntakeProgram program(**port);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, program));
}
