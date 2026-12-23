// Crypto/ContentCut.h
//
// Where a large content is cut into the pieces that are stored and synced one by one (ADR-081). The content says where,
// so an edit moves only the cuts beside it. A secret says where too, so whoever sees the sizes of the pieces can't tell
// what was cut. A table of secret numbers, as most such cutters have, does not do that: it can be computed from one
// known file and its pieces' sizes (Truong and others, "Breaking and Fixing Content-Defined Chunking", 2025). Here every
// decision is a pseudorandom function's, over the 64 bytes before it.
//
// The sizes still say how large the whole is. Padding, which is drawn here as well, makes that coarse.
#pragma once

#include "Crypto/SecretBytes.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t CUT_SECRET_BYTES = 32;

/// A piece is at least this large, unless it is the last, and at most the other. Between them it ends with a chance of
/// one in CUT_ODDS at every byte. So a piece has about 1.2 MiB.
inline constexpr std::size_t PIECE_BYTES_MIN = std::size_t{256} * 1024;
inline constexpr std::size_t PIECE_BYTES_MAX = (std::size_t{4} * 1024 * 1024) - 1;
inline constexpr std::uint32_t CUT_ODDS = std::uint32_t{1} << 20u;

/// Other bounds than what is stored has, for tests that can't wait for so much content.
struct CutBounds
{
  std::size_t pieceBytesMin = PIECE_BYTES_MIN; // CUT_WINDOW_BYTES or more
  std::size_t pieceBytesMax = PIECE_BYTES_MAX;
  std::uint32_t odds = CUT_ODDS; // a power of two
};

/// How many bytes before it decide a cut.
inline constexpr std::size_t CUT_WINDOW_BYTES = 64;

/// The secret that a content's cuts are made with, when it is first cut. The versions after it keep it.
void DeriveCutSecret(std::span<const std::uint8_t, 32> _contentKey, std::span<const std::uint8_t, 32> _object,
                     SecretBytes<CUT_SECRET_BYTES>& _outSecret) noexcept;

/// How large content of `_contentBytes` is with its padding: rounded up so that the size keeps about as many leading bits as
/// the size of its exponent (Padmé; Nikitin and others, "Reducing Metadata Leakage from Encrypted Files and
/// Communication with PURBs", 2019). That is at most 12% more, and at most 3.2% from 1 MiB on. Sizes from 2^62 on stay as they are.
[[nodiscard]] std::uint64_t PaddedBytes(std::uint64_t _contentBytes) noexcept;

class ContentCut
{
public:
  explicit ContentCut(const SecretBytes<CUT_SECRET_BYTES>& _secret, const CutBounds& _bounds = {}) noexcept;

  /// How much of `_rest` is the next piece. `_rest` is what follows the last cut: all of it, or as much as a piece has at
  /// most. Zero for nothing.
  [[nodiscard]] std::size_t PieceBytes(std::span<const std::uint8_t> _rest) const noexcept;

  /// The padding from its byte `_offsetBytes` on, which is a multiple of 64. It can't be told from content by where it is cut,
  /// and it is the same for every version. False, with nothing written, past 2^38 bytes.
  [[nodiscard]] bool Pad(std::uint64_t _offsetBytes, std::span<std::uint8_t> _outPadding) const noexcept;

private:
  SecretBytes<32> m_decisionKey;
  SecretBytes<32> m_paddingKey;
  SecretBytes<16> m_points; // two, eight bytes each, that the window is hashed at
  CutBounds m_bounds;
};

} // namespace Neuron::Crypto
