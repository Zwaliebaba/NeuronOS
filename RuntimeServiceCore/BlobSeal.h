// RuntimeServiceCore/BlobSeal.h
//
// Content that is too large for one chunk, cut into pieces before it is sealed, and put together again (ADR-081). The first chunk
// of its manifest is its layout: how large it is and how large each piece is. The others are the pieces in order. The
// padding follows the content and is cut with it, so only whoever opens the layout knows where the content ends.
//
// A writer in one epoch seals the same piece to the same chunk (ADR-038). So a version whose content differs a little
// has a few chunks that the store does not hold, and those are what is written and synced.
#pragma once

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

  /// Which piece holds a byte of the content, and where that piece begins. Nothing past the end.
  struct PieceAt
  {
    std::size_t piece = 0;
    std::uint64_t startBytes = 0;
  };
  [[nodiscard]] std::optional<PieceAt> Find(std::uint64_t _offsetBytes) const noexcept;
};

/// Seals a blob as it is handed over, and holds no more of it than one piece. What it gives has to be stored as it comes.
class BlobSealer
{
public:
  using Chunks = std::vector<std::vector<std::uint8_t>>;

  BlobSealer(const EpochKey& _key, const Crypto::Hash256& _epoch, const Crypto::Hash256& _writer,
             Crypto::SecretBytes<Crypto::CUT_SECRET_BYTES> _cutSecret, const Crypto::CutBounds& _bounds = {}) noexcept;
  ~BlobSealer();
  BlobSealer(const BlobSealer&) = delete;
  BlobSealer& operator=(const BlobSealer&) = delete;

  /// Takes the next bytes, and gives the pieces that are complete with them. Nothing when there are more than a manifest
  /// has room for, and from then on.
  [[nodiscard]] std::optional<Chunks> Add(std::span<const std::uint8_t> _content) noexcept;

  /// Pads and gives the last pieces. The layout comes after all others, and is the first in the manifest.
  struct End
  {
    Chunks pieces;
    std::vector<std::uint8_t> layout;
  };
  [[nodiscard]] std::optional<End> Finish() noexcept;

private:
  /// Seals pieces while there is enough to say how large the next one is.
  [[nodiscard]] bool TakePieces(bool _isLast, Chunks& _outChunks) noexcept;
  [[nodiscard]] std::optional<std::vector<std::uint8_t>> SealFormed(std::uint8_t _form,
                                                                    std::span<const std::uint8_t> _content) const noexcept;

  Crypto::WriterKey m_writer;
  Crypto::ContentCut m_cut;
  std::size_t m_pieceBytesMax;
  BlobLayout m_layout;
  std::vector<std::uint8_t> m_rest;
  bool m_isTooLarge = false;
};

/// The layout in a blob's first chunk, or nothing when that is not one this writer sealed, or does not add up.
[[nodiscard]] std::optional<BlobLayout> OpenLayout(const EpochKey& _key, const Crypto::Hash256& _epoch, const Crypto::Hash256& _writer,
                                                   std::span<const std::uint8_t> _chunk) noexcept;

/// The content in one of its pieces, without padding. Nothing when it is not that piece. A piece of padding alone has none.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> OpenPiece(const EpochKey& _key, const Crypto::Hash256& _epoch,
                                                                 const Crypto::Hash256& _writer, const BlobLayout& _layout,
                                                                 std::size_t _piece, std::span<const std::uint8_t> _chunk) noexcept;

} // namespace Neuron::RuntimeServiceCore
