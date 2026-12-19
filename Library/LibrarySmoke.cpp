// Library/LibrarySmoke.cpp
//
// The placeholder declared in LibrarySmoke.h. Delete both when the first real translation unit lands in Library.
//
// It also includes Machine.h, so that the machine assertions are compiled from the first commit. Whatever replaces
// this file takes that include over.
#include "pch.h"
#include "Library/LibrarySmoke.h"
#include "Library/Machine.h"

namespace Neuron::Library
{

std::uint32_t LibrarySmokeValue() noexcept
{
  return 1;
}

} // namespace Neuron::Library
