// RuntimeServiceCore/BlobSeal.cpp
#include "pch.h"
#include "RuntimeServiceCore/BlobSeal.h"

#include "Crypto/SecureWipe.h"
#include "Encoding/Chunk.h"

#include <algorithm>
#include <numeric>
#include <utility>

namespace Neuron::RuntimeServiceCore
{

static_assert(Crypto::PIECE_BYTES_MAX == CONTENT_BYTES_MAX, "a piece and its form fill a chunk");

namespace
{

/// The form, the secret and how large the content is. The pieces' sizes follow, four bytes each.
constexpr std::size_t LAYOUT_HEADER_BYTES = 1 + Crypto::CUT_SECRET_BYTES + 8;
static_assert(LAYOUT_HEADER_BYTES + (4 * PIECES_MAX) <= Encoding::CHUNK_CONTENT_BYTES_MAX);

void AppendNumber(std::vector<std::uint8_t>& _outBytes, std::uint64_t _value, std::size_t _count) noexcept
{
  for (std::size_t index = 0; index < _count; ++index)
  {
    _outBytes.push_back(static_cast<std::uint8_t>(_value >> (8 * index)));
  }
}

[[nodiscard]] std::uint64_t NumberAt(std::span<const std::uint8_t> _bytes) noexcept
{
  std::uint64_t value = 0;
  for (std::size_t index = 0; index < _bytes.size(); ++index)
  {
    value |= std::uint64_t{_bytes[index]} << (8 * index);
  }
  return value;
}

[[nodiscard]] std::optional<std::vector<std::uint8_t>> SealBytes(const Crypto::WriterKey& _writer,
                                                                 std::span<const std::uint8_t> _formed) noexcept
{
  const auto chunk = Encoding::SealChunk(_writer, _formed);
  if (!chunk)
  {
    return std::nullopt;
  }
  auto bytes = Encoding::WriteChunk(*chunk);
  return bytes ? std::optional(std::move(*bytes)) : std::nullopt;
}

[[nodiscard]] std::optional<std::vector<std::uint8_t>> SealFormed(const Crypto::WriterKey& _writer,
                                                                  std::vector<std::uint8_t> _formed) noexcept
{
  auto chunk = SealBytes(_writer, _formed);
  Crypto::SecureWipe(_formed.data(), _formed.size());
  return chunk;
}

/// What is in a chunk of this form, the form left out.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> OpenFormed(const EpochKey& _key, const Crypto::Hash256& _epoch,
                                                                  const Crypto::Hash256& _writer, std::uint8_t _form,
                                                                  std::span<const std::uint8_t> _chunk) noexcept
{
  const auto chunk = Encoding::ReadChunk(_chunk);
  if (!chunk)
  {
    return std::nullopt;
  }
  const Crypto::WriterKey writer{_key, _epoch, _writer};
  auto formed = Encoding::OpenChunk(writer, *chunk);
  if (!formed || formed->empty() || formed->front() != _form)
  {
    return std::nullopt;
  }
  formed->erase(formed->begin());
  return formed;
}

} // namespace

std::optional<std::vector<std::uint8_t>> SealLayout(const Crypto::WriterKey& _writer, const BlobLayout& _layout) noexcept
{
  if (_layout.pieceBytes.size() > PIECES_MAX)
  {
    return std::nullopt;
  }
  std::vector<std::uint8_t> formed;
  formed.reserve(LAYOUT_HEADER_BYTES + (4 * _layout.pieceBytes.size()));
  formed.push_back(LAYOUT_FORM);
  formed.insert(formed.end(), _layout.cutSecret.View().begin(), _layout.cutSecret.View().end());
  AppendNumber(formed, _layout.contentBytes, 8);
  for (const std::uint32_t bytes : _layout.pieceBytes)
  {
    AppendNumber(formed, bytes, 4);
  }
  return SealFormed(_writer, std::move(formed));
}

std::optional<std::vector<std::uint8_t>> SealPiece(const Crypto::WriterKey& _writer, std::span<const std::uint8_t> _piece) noexcept
{
  std::vector<std::uint8_t> formed;
  formed.reserve(_piece.size() + 1);
  formed.push_back(PIECE_FORM);
  formed.insert(formed.end(), _piece.begin(), _piece.end());
  return SealFormed(_writer, std::move(formed));
}

std::optional<BlobLayout> OpenLayout(const EpochKey& _key, const Crypto::Hash256& _epoch, const Crypto::Hash256& _writer,
                                     std::span<const std::uint8_t> _chunk) noexcept
{
  auto bytes = OpenFormed(_key, _epoch, _writer, LAYOUT_FORM, _chunk);
  if (!bytes)
  {
    return std::nullopt;
  }
  std::optional<BlobLayout> layout;
  std::span<const std::uint8_t> rest(*bytes);
  if (rest.size() >= LAYOUT_HEADER_BYTES - 1 && (rest.size() - (LAYOUT_HEADER_BYTES - 1)) % 4 == 0 &&
      (rest.size() - (LAYOUT_HEADER_BYTES - 1)) / 4 <= PIECES_MAX)
  {
    layout.emplace();
    std::ranges::copy(rest.first<Crypto::CUT_SECRET_BYTES>(), layout->cutSecret.Fill().begin());
    layout->contentBytes = NumberAt(rest.subspan<Crypto::CUT_SECRET_BYTES, 8>());
    for (rest = rest.subspan(LAYOUT_HEADER_BYTES - 1); !rest.empty(); rest = rest.subspan(4))
    {
      layout->pieceBytes.push_back(static_cast<std::uint32_t>(NumberAt(rest.first<4>())));
    }
    // One layout for one content: no piece is empty or larger than a chunk, and together they are the padded content.
    const bool isEveryPiece =
      std::ranges::all_of(layout->pieceBytes, [](std::uint32_t _bytes) { return _bytes != 0 && _bytes <= Crypto::PIECE_BYTES_MAX; });
    if (!isEveryPiece || std::accumulate(layout->pieceBytes.begin(), layout->pieceBytes.end(), std::uint64_t{0}) !=
                           Crypto::PaddedBytes(layout->contentBytes))
    {
      layout.reset();
    }
  }
  Crypto::SecureWipe(bytes->data(), bytes->size());
  return layout;
}

std::optional<std::vector<std::uint8_t>> OpenPiece(const EpochKey& _key, const Crypto::Hash256& _epoch, const Crypto::Hash256& _writer,
                                                   std::uint32_t _pieceBytes, std::span<const std::uint8_t> _chunk) noexcept
{
  auto piece = OpenFormed(_key, _epoch, _writer, PIECE_FORM, _chunk);
  if (piece && piece->size() != _pieceBytes)
  {
    Crypto::SecureWipe(piece->data(), piece->size());
    piece.reset();
  }
  return piece;
}

} // namespace Neuron::RuntimeServiceCore
