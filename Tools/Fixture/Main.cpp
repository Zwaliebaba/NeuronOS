// Tools/Fixture/Main.cpp
//
// A placeholder for the program. It calls FixtureCore's placeholder, so that the build proves it links its library.
#include "pch.h"
#include "Tools/FixtureCore/FixtureCoreSmoke.h"

int main()
{
  return Neuron::FixtureCore::FixtureCoreSmokeValue() == 1 ? 0 : 1;
}
