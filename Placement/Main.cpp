// Placement/Main.cpp
//
// A placeholder for the program. It calls PlacementCore's placeholder, so that the build proves it links its library.
#include "pch.h"
#include "PlacementCore/PlacementCoreSmoke.h"

int main()
{
  return Neuron::PlacementCore::PlacementCoreSmokeValue() == 1 ? 0 : 1;
}
