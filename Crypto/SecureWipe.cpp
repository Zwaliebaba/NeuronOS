// Crypto/SecureWipe.cpp
#include "pch.h"
#include "Crypto/SecureWipe.h"

namespace Neuron::Crypto
{

void SecureWipe(void* _bytes, std::size_t _byteCount) noexcept
{
  // A write through a volatile lvalue is part of what the program does, so it is made whether or not anything reads
  // the byte afterwards.
  volatile std::uint8_t* bytes = static_cast<volatile std::uint8_t*>(_bytes);
  for (std::size_t index = 0; index < _byteCount; ++index)
  {
    bytes[index] = 0;
  }
}

} // namespace Neuron::Crypto
