// Broker/Main.cpp
//
// A placeholder for the program. It calls BrokerCore's placeholder, so that the build proves it links its library.
#include "pch.h"
#include "BrokerCore/BrokerCoreSmoke.h"

int main()
{
  return Neuron::BrokerCore::BrokerCoreSmokeValue() == 1 ? 0 : 1;
}
