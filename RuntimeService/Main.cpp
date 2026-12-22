// RuntimeService/Main.cpp
//
// The runtime's service as a process: it opens its port and runs RuntimeServiceCore's program on it (ADR-060).
#include "pch.h"

#include "Platform/OpenPort.h"
#include "Platform/Program.h"
#include "RuntimeServiceCore/RuntimeProgram.h"

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return static_cast<int>(Neuron::RuntimeServiceCore::RuntimeExit::BadStart);
  }
  Neuron::RuntimeServiceCore::RuntimeProgram program(**port);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, program));
}
