// SecurityKey/Main.cpp
//
// The program that asks a security key: it opens the port and runs SecurityKeyCore's program on it (ADR-146). Like every
// program of NeuronCore it is linked with neither webauthn nor user32: the port loads them when it asks.
#include "pch.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"
#include "SecurityKeyCore/SecurityKeyProgram.h"

namespace
{
// Not one of the program's own statuses.
constexpr int NO_PORT_STATUS = 100;
} // namespace

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return NO_PORT_STATUS;
  }
  Neuron::SecurityKeyCore::SecurityKeyProgram asker(**port);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, asker));
}
