// Launcher/Main.cpp
//
// The launcher as a program: it opens the port, makes the launcher and runs it. What it does is in LauncherCore.
#include "pch.h"
#include "LauncherCore/Launcher.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return static_cast<int>(Neuron::LauncherCore::EXIT_NOT_STARTED);
  }
  Neuron::LauncherCore::Launcher launcher(**port, (*port)->StartupBytes());
  return static_cast<int>(Neuron::Platform::RunProgram(**port, launcher));
}
