// Encoding/EpochKey.h
//
// Putting an epoch's key into a wrap and getting it out again (ADR-049). Whoever makes a record writes its head, wraps
// the key for each reader against the head's context, and then signs the whole.
#pragma once

#include "Crypto/ContentCipher.h"
#include "Crypto/Hash256.h"
#include "Crypto/SecretBytes.h"
#include "Crypto/XWing.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/Keys.h"

#include <cstdint>
#include <optional>
#include <span>

namespace Neuron::Encoding
{

using EpochKey = Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES>;

/// Wraps `_key` for the holder of `_reader`. `_context` is WrapContextOf the head of the record the wrap goes into, and
/// `_random` comes from the platform's generator and is used for this wrap alone. Nothing when `_reader` is anything but
/// one X-Wing key: a wrap under a part of a group would be weaker than the group says.
[[nodiscard]] std::optional<WrappedKey> WrapEpochKey(const Crypto::Hash256& _context, const KeyGroup& _reader, const EpochKey& _key,
                                                     std::span<const std::uint8_t, Crypto::XWING_RANDOM_BYTES> _random) noexcept;

/// Gets the key out of `_wrap`. `_commitment` is the one in the epoch's record, for a grant too. Nothing when the wrap is
/// of an algorithm this build does not know, was not made for this reader and this context, or holds another key than
/// the record commits to. A device that wrote under such a key would write what no other reader can open.
[[nodiscard]] std::optional<EpochKey> OpenEpochKey(const Crypto::Hash256& _context, const Crypto::Hash256& _commitment,
                                                   const Crypto::XWingPrivateKey& _reader, const WrappedKey& _wrap) noexcept;

} // namespace Neuron::Encoding
