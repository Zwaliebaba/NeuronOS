// Instance/Main.cpp
//
// A placeholder for the program. It calls InstanceCore's placeholder, so that the build proves it links its library.
#include "pch.h"
#include "InstanceCore/InstanceCoreSmoke.h"

int main()
{
  return Neuron::InstanceCore::InstanceCoreSmokeValue() == 1 ? 0 : 1;
}
