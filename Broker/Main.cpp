// Broker/Main.cpp
//
// The identity broker as a program: it opens the port, makes the broker and runs it. What it does is in BrokerCore.
#include "pch.h"
#include "BrokerCore/Broker.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return static_cast<int>(Neuron::BrokerCore::EXIT_NOT_STARTED);
  }
  Neuron::BrokerCore::Broker broker(**port);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, broker));
}
