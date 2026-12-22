// RuntimeService/Main.cpp
//
// A placeholder for the program. It calls RuntimeServiceCore's placeholder, so that the build proves it links its library.
#include "pch.h"
#include "RuntimeServiceCore/RuntimeServiceCoreSmoke.h"

int main()
{
  return Neuron::RuntimeServiceCore::RuntimeServiceCoreSmokeValue() == 1 ? 0 : 1;
}
