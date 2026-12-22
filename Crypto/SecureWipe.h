// Crypto/SecureWipe.h
//
// Wiping a secret as soon as it is no longer needed (AGENTS.md R15). An ordinary fill just before an object dies is a
// store nobody reads, and an optimizer may leave it out. This one it may not.
//
// It reaches the object it is given and nothing else: a copy the compiler kept in a register or spilled to the stack is
// out of reach of any code in the language.
#pragma once

#include <cstddef>
#include <type_traits>

namespace Neuron::Crypto
{

/// Sets the `_byteCount` bytes from `_bytes` on to zero.
void SecureWipe(void* _bytes, std::size_t _byteCount) noexcept;

/// Sets every byte of `_object` to zero. The object holds the secret itself and does not point at it: wiping a span
/// or a pointer would wipe where the secret is and leave the secret.
template <typename T>
  requires (std::is_trivially_copyable_v<T> && !std::is_pointer_v<T> && !requires(T& _view) { typename T::element_type; })
void SecureWipeObject(T& _object) noexcept
{
  SecureWipe(&_object, sizeof(T));
}

} // namespace Neuron::Crypto
