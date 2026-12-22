// Gate/Main.cpp
//
// The network gate's program (ADR-051). The launcher starts it, confined, with the right to open sockets and nothing else.
#include "pch.h"
#include "GateCore/Gate.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return static_cast<int>(Neuron::GateCore::GateExit::BadStart);
  }
  Neuron::GateCore::Gate gate(**port);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, gate));
}
