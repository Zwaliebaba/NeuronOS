// ObjectStore/Main.cpp
//
// A placeholder for the program. It calls ObjectStoreCore's placeholder, so that the build proves it links its library.
#include "pch.h"
#include "ObjectStoreCore/ObjectStoreCoreSmoke.h"

int main()
{
  return Neuron::ObjectStoreCore::ObjectStoreCoreSmokeValue() == 1 ? 0 : 1;
}
