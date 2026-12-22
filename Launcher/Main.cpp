// Launcher/Main.cpp
//
// A placeholder for the program. It calls LauncherCore's placeholder, so that the build proves it links its library.
#include "pch.h"
#include "LauncherCore/LauncherCoreSmoke.h"

int main()
{
  return Neuron::LauncherCore::LauncherCoreSmokeValue() == 1 ? 0 : 1;
}
