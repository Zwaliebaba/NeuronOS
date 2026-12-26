// Tools/SigningRuntime/Main.cpp
//
// The runtime's service with the fixture's software root keys as what signs when the person at the screen says yes, for
// the two-machine test (Design/Demonstrator.md). The product has no root key yet, so without this nobody could add a
// device at a screen. THE KEYS ARE NO SECRET: whoever has the fixture's seed has them. The test package holds it under
// the runtime's name, so the launcher starts it confined as it starts the runtime. It is in no installation of
// NeuronCore.
#include "pch.h"

#include "Platform/OpenPort.h"
#include "Platform/Program.h"
#include "RuntimeServiceCore/RuntimeProgram.h"
#include "Tools/FixtureCore/OwnerBox.h"

namespace
{

constexpr Neuron::FixtureCore::FixtureSeed SEED = 1; // as the test package's installations are made

} // namespace

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return static_cast<int>(Neuron::RuntimeServiceCore::RuntimeExit::BadStart);
  }
  Neuron::FixtureCore::FixtureRootKeys rootKeys(SEED);
  Neuron::FixtureCore::FixtureFallbackKeys fallbackKeys(SEED);
  Neuron::RuntimeServiceCore::RuntimeProgram program(**port, Neuron::RuntimeServiceCore::RuntimeSettings{}, &rootKeys, &fallbackKeys);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, program));
}
