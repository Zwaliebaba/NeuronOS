// ObjectStore/Main.cpp
//
// The object store as a program: it opens the port, makes the store and runs it. What it does is in ObjectStoreCore.
#include "pch.h"
#include "ObjectStoreCore/ObjectStore.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return static_cast<int>(Neuron::ObjectStoreCore::EXIT_NOT_STARTED);
  }
  Neuron::ObjectStoreCore::ObjectStore store(**port);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, store));
}
