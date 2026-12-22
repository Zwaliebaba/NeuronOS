// Encoding/EpochKey.cpp
#include "pch.h"
#include "Encoding/EpochKey.h"
#include "Crypto/KeyWrap.h"

#include <cstddef>

namespace Neuron::Encoding
{

namespace
{

constexpr std::size_t XWING_WRAP_BYTES = Crypto::CONTENT_KEY_BYTES + Crypto::WRAP_OVERHEAD_BYTES;
static_assert(XWING_WRAP_BYTES <= WRAPPED_KEY_BYTES_MAX);

} // namespace

std::optional<WrappedKey> WrapEpochKey(const Crypto::Hash256& _context, const KeyGroup& _reader, const EpochKey& _key,
                                       std::span<const std::uint8_t, Crypto::XWING_RANDOM_BYTES> _random) noexcept
{
  const auto name = NameOf(_reader);
  if (!name || _reader.keys.size() != 1 || _reader.keys[0].algorithm != Crypto::WRAP_ALGORITHM_XWING ||
      _reader.keys[0].bytes.size() != Crypto::XWING_PUBLIC_KEY_BYTES)
  {
    return std::nullopt;
  }
  WrappedKey wrap{.keyGroup = *name, .algorithm = Crypto::WRAP_ALGORITHM_XWING, .bytes = {}};
  wrap.bytes.resize(XWING_WRAP_BYTES);
  const auto publicKey = std::span(_reader.keys[0].bytes).first<Crypto::XWING_PUBLIC_KEY_BYTES>();
  if (!Crypto::WrapFor(publicKey, _context, {}, _key.View(), _random, wrap.bytes))
  {
    return std::nullopt;
  }
  return wrap;
}

std::optional<EpochKey> OpenEpochKey(const Crypto::Hash256& _context, const Crypto::Hash256& _commitment,
                                     const Crypto::XWingPrivateKey& _reader, const WrappedKey& _wrap) noexcept
{
  std::optional<EpochKey> key(std::in_place);
  if (_wrap.algorithm != Crypto::WRAP_ALGORITHM_XWING || _wrap.bytes.size() != XWING_WRAP_BYTES ||
      !Crypto::Unwrap(_reader, _context, {}, _wrap.bytes, key->Fill()) || Crypto::CommitToEpochKey(*key) != _commitment)
  {
    key.reset();
  }
  return key;
}

} // namespace Neuron::Encoding
