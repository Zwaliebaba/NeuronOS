// Platform/Program.cpp
#include "pch.h"

#include "Platform/Program.h"

namespace Neuron::Platform
{

Program::~Program() = default;

std::uint32_t RunProgram(Port& _port, Program& _program) noexcept
{
  NextTurn next = _program.Start();
  while (!next.exitStatus)
    next = _program.OnEvent(_port.Wait(next.deadlineNanoseconds));
  return *next.exitStatus;
}

} // namespace Neuron::Platform
