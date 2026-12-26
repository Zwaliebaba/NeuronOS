// RuntimeServiceCore/LargeContent.h
//
// The content of an object as an activation reads and changes it, where the content may be far larger than what is held in
// memory (ADR-126, ADR-127). It is a row of parts: pieces that are stored, by their names, and bytes that were changed
// and are not sealed yet. Settling cuts and seals those bytes, and nothing beside them that is still cut where it was.
//
// Where a piece ends depends on nothing before its beginning (Crypto/ContentCut.h). So once a cut falls again where an
// old piece began, every piece from there on is what cutting the whole anew would give, and is kept by its name.
//
// It does nothing itself: it says which piece it has to be given, or which chunk has to be stored.
#pragma once

#include "Crypto/ContentCipher.h"
#include "Crypto/ContentCut.h"
#include "Crypto/Hash256.h"
#include "Encoding/Manifest.h"
#include "RuntimeServiceCore/BlobSeal.h"
#include "RuntimeServiceCore/ContentSeal.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// The content version of a layout and its pieces, where a manifest has 1 for content that is one chunk.
inline constexpr std::uint32_t LARGE_CONTENT_VERSION = 2;
/// The most that is read or written at once.
inline constexpr std::uint32_t CONTENT_PART_BYTES_MAX = std::uint32_t{512} * 1024;
/// The largest content. Even if every piece had the least size, a manifest would have room for them and their padding.
inline constexpr std::uint64_t LARGE_CONTENT_BYTES_MAX = std::uint64_t{4} * 1024 * 1024 * 1024;
static_assert((LARGE_CONTENT_BYTES_MAX / Crypto::PIECE_BYTES_MIN) * 2 < PIECES_MAX);

/// Which pieces of earlier epochs were sealed anew, and as what. An activation that ran out of time while it sealed a large
/// content again is not begun from nothing the next time. The chunks are in the store, which keeps what was given to it
/// for as long as it runs (ADR-114), and it runs as long as whoever holds this does (ADR-057).
class SealedAnew
{
public:
  [[nodiscard]] const Encoding::ManifestChunk* Find(const Crypto::Hash256& _old, const Crypto::Hash256& _epoch,
                                                    const Crypto::Hash256& _writer) const noexcept;
  /// Forgets all others first when there are as many as the largest content has.
  void Keep(const Crypto::Hash256& _old, const Encoding::ManifestChunk& _new) noexcept;

private:
  static constexpr std::size_t KEPT_MAX = 32768;
  std::map<Crypto::Hash256, Encoding::ManifestChunk> m_kept;
};

class LargeContent
{
public:
  /// Content that was never cut, such as a value, or none.
  explicit LargeContent(std::vector<std::uint8_t> _content = {}, const Crypto::CutBounds& _bounds = {}) noexcept;
  /// Content as a version of it is stored. Nothing when the layout has not as many pieces as the manifest names.
  [[nodiscard]] static std::optional<LargeContent> FromLayout(BlobLayout _layout, std::span<const Encoding::ManifestChunk> _pieces,
                                                              const Crypto::CutBounds& _bounds = {}) noexcept;

  ~LargeContent();
  LargeContent(const LargeContent&) = delete;
  LargeContent& operator=(const LargeContent&) = delete;
  LargeContent(LargeContent&&) noexcept = default;
  LargeContent& operator=(LargeContent&&) noexcept = default;

  [[nodiscard]] std::uint64_t SizeBytes() const noexcept
  {
    return m_contentBytes;
  }

  /// The next piece that has to be handed over before these bytes can be read or replaced. Nothing when none has to be.
  [[nodiscard]] std::optional<Encoding::ManifestChunk> MissingToRead(std::uint64_t _offsetBytes, std::uint32_t _byteCount) const noexcept;
  [[nodiscard]] std::optional<Encoding::ManifestChunk> MissingToReplace(std::uint64_t _offsetBytes,
                                                                        std::uint64_t _removedBytes) const noexcept;
  /// Takes the chunk of a piece that was missing. A few are held. False when it is not that piece.
  [[nodiscard]] bool TakePiece(const Encoding::ManifestChunk& _named, const EpochKey& _key, std::span<const std::uint8_t> _chunk) noexcept;

  /// The bytes from an offset on, as many as there are of them. Only when none is missing, and at most
  /// CONTENT_PART_BYTES_MAX.
  [[nodiscard]] std::vector<std::uint8_t> Read(std::uint64_t _offsetBytes, std::uint32_t _byteCount) const noexcept;
  /// Puts bytes in the place of others. Only when none is missing, and the replaced ones are within the content.
  void Replace(std::uint64_t _offsetBytes, std::uint64_t _removedBytes, std::span<const std::uint8_t> _bytes) noexcept;

  /// How many bytes are held because they are not sealed yet.
  [[nodiscard]] std::uint64_t OpenBytes() const noexcept;

  /// Whom to seal as from now on. Content that was never cut gets its cut secret here.
  void SetWriter(const EpochKey& _key, const Crypto::Hash256& _object, const Crypto::Hash256& _epoch,
                 const Crypto::Hash256& _writer) noexcept;
  [[nodiscard]] bool HasWriter() const noexcept
  {
    return m_writerKey.has_value();
  }

  /// What settling needs next, one piece at a time, so that a step takes no longer than cutting and sealing one.
  struct NeedsPiece
  {
    Encoding::ManifestChunk named;
  };
  struct NeedsKept
  {
    std::vector<std::uint8_t> chunk;
  };
  struct Settled
  {
  };
  struct CannotSettle
  {
  };
  using Step = std::variant<NeedsPiece, NeedsKept, Settled, CannotSettle>;

  /// Seals what is certain not to be cut elsewhere by a write at the end, to have less in memory. Only after SetWriter.
  [[nodiscard]] Step SealSome(const SealedAnew& _anew) noexcept;
  /// Seals all, with the padding and the layout. Settled when `Chunks` names everything. Only after SetWriter.
  [[nodiscard]] Step SealAll(const SealedAnew& _anew) noexcept;
  /// The store holds the chunk of the last step.
  void OnKept(const Crypto::Hash256& _name, SealedAnew& _anew) noexcept;

  /// The layout and the pieces, as a manifest names them. Only when all is settled.
  [[nodiscard]] std::vector<Encoding::ManifestChunk> Chunks() const noexcept;

private:
  /// R8: a private aggregate, so plain fields.
  struct Part
  {
    std::optional<Encoding::ManifestChunk> chunk; // none where the bytes are here
    std::uint32_t pieceBytes = 0;                 // with the padding in it
    std::uint64_t contentBytes = 0;               // none in a piece of padding
    bool isCutByEnd = false;                      // it may have ended there only because the content did
    bool hasToBeOpened = false;                   // and the content no longer does
    std::vector<std::uint8_t> open;
  };
  struct Opened
  {
    Crypto::Hash256 name{};
    std::vector<std::uint8_t> piece;
  };
  /// What the chunk of the last step becomes once it is stored.
  struct Pending
  {
    std::optional<std::size_t> part; // none for the layout, and the number of parts for a piece of padding
    std::optional<Crypto::Hash256> anewOf;
    std::uint32_t pieceBytes = 0;
    std::uint64_t contentBytes = 0;
    bool isCutByEnd = false;
  };

  /// What is read or replaced at once lies in whole pieces within it and one at either end, so all of them are held together.
  static constexpr std::size_t OPENED_BYTES_MAX = std::size_t{3} * Crypto::PIECE_BYTES_MAX;
  static_assert(OPENED_BYTES_MAX > (std::size_t{2} * Crypto::PIECE_BYTES_MAX) + CONTENT_PART_BYTES_MAX);

  [[nodiscard]] const Opened* FindOpened(const Crypto::Hash256& _name) const noexcept;
  [[nodiscard]] std::optional<Encoding::ManifestChunk> MissingInside(std::uint64_t _offsetBytes) const noexcept;
  [[nodiscard]] bool IsOfWriter(const Encoding::ManifestChunk& _chunk) const noexcept;
  void OpenInside(std::uint64_t _offsetBytes) noexcept;
  void Open(std::size_t _part, std::span<const std::uint8_t> _piece) noexcept;
  void DropPadding() noexcept;
  void Join() noexcept;
  [[nodiscard]] Step Next(const SealedAnew& _anew, bool _isAll) noexcept;
  /// Nothing when the part is to be looked at again: it has taken the next piece in.
  [[nodiscard]] std::optional<Step> CutOpen(std::size_t _part, bool _isEnd) noexcept;
  [[nodiscard]] Step SealPart(std::span<const std::uint8_t> _piece, const Pending& _pending) noexcept;
  [[nodiscard]] Step SealPaddingOrLayout() noexcept;
  [[nodiscard]] bool AppendPadding(std::vector<std::uint8_t>& _bytes, std::uint64_t _offsetBytes, std::uint64_t _byteCount) const noexcept;

  Crypto::CutBounds m_bounds;
  std::vector<Part> m_parts; // never two beside each other whose bytes are here
  std::uint64_t m_contentBytes = 0;
  std::deque<Opened> m_opened; // the last that were handed over
  std::size_t m_openedBytes = 0;
  std::optional<Crypto::SecretBytes<Crypto::CUT_SECRET_BYTES>> m_cutSecret;
  std::optional<Crypto::ContentCut> m_cut;
  std::optional<Crypto::WriterKey> m_writerKey;
  Crypto::Hash256 m_epoch{};
  Crypto::Hash256 m_writer{};
  std::optional<Pending> m_pending;
  std::optional<Encoding::ManifestChunk> m_layout;
};

} // namespace Neuron::RuntimeServiceCore
