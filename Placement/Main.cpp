// Placement/Main.cpp
//
// The placement scheduler's program: it opens the port and runs PlacementCore's service on it (ADR-064).
#include "pch.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"
#include "PlacementCore/PlacementService.h"

namespace
{
// Not one of the service's own statuses.
constexpr int NO_PORT_STATUS = 100;
} // namespace

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return NO_PORT_STATUS;
  }
  Neuron::PlacementCore::PlacementService service(**port);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, service));
}
