// Gate/Main.cpp
//
// A placeholder for the program. It calls GateCore's placeholder, so that the build proves it links its library.
#include "pch.h"
#include "GateCore/GateCoreSmoke.h"

int main()
{
  return Neuron::GateCore::GateCoreSmokeValue() == 1 ? 0 : 1;
}
