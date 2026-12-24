// Screen/Main.cpp
//
// The screen's program: it opens the port and runs ScreenCore's program on it (ADR-106). Like every program of NeuronCore
// it is linked with neither user32 nor gdi32: the port loads them where a display was granted (ADR-123).
#include "pch.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"
#include "ScreenCore/ScreenProgram.h"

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
  Neuron::ScreenCore::ScreenProgram screen(**port);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, screen));
}
