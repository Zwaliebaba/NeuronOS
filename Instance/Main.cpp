// Instance/Main.cpp
//
// The process an instance runs in: it opens its port and runs InstanceCore's program on it (ADR-058).
#include "pch.h"

#include "InstanceCore/InstanceProgram.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return static_cast<int>(Neuron::InstanceCore::InstanceExit::ChannelFailed);
  }
  Neuron::InstanceCore::InstanceProgram program(**port);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, program));
}
