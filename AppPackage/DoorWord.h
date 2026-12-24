// AppPackage/DoorWord.h
//
// The one word that whoever handed a package in gets back (ADR-142). It says what the package was found to be, and
// nothing of the installation or of what a person then does.
#pragma once

#include <cstdint>

namespace Neuron::AppPackage
{

enum class DoorWord : std::uint8_t
{
  Whole = 1,           // nothing is wrong with it, and it waits for the person at the screen
  TooLarge = 2,        // more than PACKAGE_BYTES_MAX
  NotAPackage = 3,     // damaged, cut off, or something else altogether
  ForLaterVersion = 4, // of an encoding or signed in a way that this build does not know
  WrongSignature = 5,  // it names a publisher that did not sign it
  WrongComponent = 6,  // a component is not the one the package says, or not as the package says
  TooLate = 7          // it was not whole by the time the door closed
};
inline constexpr DoorWord DOOR_WORD_LAST = DoorWord::TooLate;

} // namespace Neuron::AppPackage
