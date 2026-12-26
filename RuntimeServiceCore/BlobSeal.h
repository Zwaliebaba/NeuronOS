// RuntimeServiceCore/BlobSeal.h
//
// Content that is too large for one chunk, cut into pieces before it is sealed, and put together again (ADR-081). The first chunk
// of its manifest is its layout: how large it is and how large each piece is. The others are the pieces in order. The
// padding follows the content and is cut with it, so only whoever opens the layout knows where the content ends.
//
// A writer in one epoch seals the same piece to the same chunk (ADR-038). So a version whose content differs a little
// has a few chunks that the store does not hold, and those are what is written and synced. LargeContent.h says which.
#pragma once

#include "Crypto/ContentCipher.h"
#include "Crypto/ContentCut.h"
#include "Crypto/Hash256.h"
#include "Crypto/SecretBytes.h"
#include "Encoding/Manifest.h"
#include "RuntimeServiceCore/ContentSeal.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// What a layout and a piece begin with, under the cipher, as other content begins with CONTENT_FORM.
inline constexpr std::uint8_t LAYOUT_FORM = 2;
inline constexpr std::uint8_t PIECE_FORM = 3;

/// The layout is one of the chunks that a manifest has room for.
inline constexpr std::size_t PIECES_MAX = Encoding::MANIFEST_CHUNKS_MAX - 1;

struct BlobLayout
{
  /// The next version is cut with the same secret, also in another epoch, or no cut would stay where it is.
  Crypto::SecretBytes<Crypto::CUT_SECRET_BYTES> cutSecret;
  std::uint64_t contentBytes = 0;
  std::vector<std::uint32_t> pieceBytes; // with the padding, which the last of them hold
};

/// The chunk that holds a layout, or a piece of the content and its padding. Nothing for a piece that is too large.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> SealLayout(const Crypto::WriterKey& _writer, const BlobLayout& _layout) noexcept;
[[nodiscard]] std::optional<std::vector<std::uint8_t>> SealPiece(const Crypto::WriterKey& _writer,
                                                                 std::span<const std::uint8_t> _piece) noexcept;

/// The layout in a blob's first chunk, or nothing when that is not one this writer sealed, or does not add up.
[[nodiscard]] std::optional<BlobLayout> OpenLayout(const EpochKey& _key, const Crypto::Hash256& _epoch, const Crypto::Hash256& _writer,
                                                   std::span<const std::uint8_t> _chunk) noexcept;

/// What is in a piece, with its padding. Nothing when it is no piece, or not one of `_pieceBytes`.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> OpenPiece(const EpochKey& _key, const Crypto::Hash256& _epoch,
                                                                 const Crypto::Hash256& _writer, std::uint32_t _pieceBytes,
                                                                 std::span<const std::uint8_t> _chunk) noexcept;

} // namespace Neuron::RuntimeServiceCore
