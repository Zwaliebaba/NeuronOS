// RuntimeServiceCore/BlobSeal.cpp
#include "pch.h"
#include "RuntimeServiceCore/BlobSeal.h"

#include "Crypto/SecureWipe.h"
#include "Encoding/Chunk.h"

#include <algorithm>
#include <array>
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

std::optional<BlobLayout::PieceAt> BlobLayout::Find(std::uint64_t _offsetBytes) const noexcept
{
  if (_offsetBytes >= contentBytes)
  {
    return std::nullopt;
  }
  PieceAt found;
  while (found.piece < pieceBytes.size() && _offsetBytes - found.startBytes >= pieceBytes[found.piece])
  {
    found.startBytes += pieceBytes[found.piece];
    ++found.piece;
  }
  return found.piece < pieceBytes.size() ? std::optional(found) : std::nullopt;
}

BlobSealer::BlobSealer(const EpochKey& _key, const Crypto::Hash256& _epoch, const Crypto::Hash256& _writer,
                       Crypto::SecretBytes<Crypto::CUT_SECRET_BYTES> _cutSecret, const Crypto::CutBounds& _bounds) noexcept
  : m_writer(_key, _epoch, _writer),
    m_cut(_cutSecret, _bounds),
    m_pieceBytesMax(_bounds.pieceBytesMax)
{
  m_layout.cutSecret = std::move(_cutSecret);
}

BlobSealer::~BlobSealer()
{
  Crypto::SecureWipe(m_rest.data(), m_rest.size());
}

std::optional<BlobSealer::Chunks> BlobSealer::Add(std::span<const std::uint8_t> _content) noexcept
{
  Chunks chunks;
  while (!_content.empty() && !m_isTooLarge)
  {
    // Once a piece may be as large as it can be, it can be told where it ends.
    const std::size_t taken = std::min(_content.size(), m_pieceBytesMax - m_rest.size());
    m_rest.insert(m_rest.end(), _content.begin(), _content.begin() + static_cast<std::ptrdiff_t>(taken));
    m_layout.contentBytes += taken;
    _content = _content.subspan(taken);
    m_isTooLarge = !TakePieces(false, chunks);
  }
  return m_isTooLarge ? std::nullopt : std::optional(std::move(chunks));
}

std::optional<BlobSealer::End> BlobSealer::Finish() noexcept
{
  End end;
  std::uint64_t left = Crypto::PaddedBytes(m_layout.contentBytes) - m_layout.contentBytes;
  std::uint64_t offset = 0;
  while (left != 0 && !m_isTooLarge)
  {
    std::array<std::uint8_t, 4096> padding{};
    const std::size_t count = std::min({padding.size(), static_cast<std::size_t>(left), m_pieceBytesMax - m_rest.size()});
    const std::uint64_t within = offset % 64;
    const std::size_t given = std::min(count, padding.size() - static_cast<std::size_t>(within));
    if (!m_cut.Pad(offset - within, padding))
    {
      return std::nullopt;
    }
    m_rest.insert(m_rest.end(), padding.begin() + static_cast<std::ptrdiff_t>(within),
                  padding.begin() + static_cast<std::ptrdiff_t>(within + given));
    offset += given;
    left -= given;
    m_isTooLarge = !TakePieces(false, end.pieces);
  }
  if (m_isTooLarge || !TakePieces(true, end.pieces))
  {
    return std::nullopt;
  }

  std::vector<std::uint8_t> formed;
  formed.reserve(LAYOUT_HEADER_BYTES + (4 * m_layout.pieceBytes.size()));
  formed.push_back(LAYOUT_FORM);
  formed.insert(formed.end(), m_layout.cutSecret.View().begin(), m_layout.cutSecret.View().end());
  AppendNumber(formed, m_layout.contentBytes, 8);
  for (const std::uint32_t bytes : m_layout.pieceBytes)
  {
    AppendNumber(formed, bytes, 4);
  }
  auto layout = SealBytes(m_writer, formed);
  Crypto::SecureWipe(formed.data(), formed.size());
  if (!layout)
  {
    return std::nullopt;
  }
  end.layout = std::move(*layout);
  return end;
}

bool BlobSealer::TakePieces(bool _isLast, Chunks& _outChunks) noexcept
{
  std::size_t done = 0;
  while (m_rest.size() - done >= (_isLast ? 1 : m_pieceBytesMax))
  {
    const std::span<const std::uint8_t> rest = std::span<const std::uint8_t>(m_rest).subspan(done);
    const std::size_t size = m_cut.PieceBytes(rest);
    auto chunk = m_layout.pieceBytes.size() < PIECES_MAX ? SealFormed(PIECE_FORM, rest.first(size)) : std::nullopt;
    if (!chunk)
    {
      return false;
    }
    _outChunks.push_back(std::move(*chunk));
    m_layout.pieceBytes.push_back(static_cast<std::uint32_t>(size));
    done += size;
  }
  m_rest.erase(m_rest.begin(), m_rest.begin() + static_cast<std::ptrdiff_t>(done));
  return true;
}

std::optional<std::vector<std::uint8_t>> BlobSealer::SealFormed(std::uint8_t _form, std::span<const std::uint8_t> _content) const noexcept
{
  std::vector<std::uint8_t> formed;
  formed.reserve(_content.size() + 1);
  formed.push_back(_form);
  formed.insert(formed.end(), _content.begin(), _content.end());
  auto chunk = SealBytes(m_writer, formed);
  Crypto::SecureWipe(formed.data(), formed.size());
  return chunk;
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
                                                   const BlobLayout& _layout, std::size_t _piece,
                                                   std::span<const std::uint8_t> _chunk) noexcept
{
  if (_piece >= _layout.pieceBytes.size())
  {
    return std::nullopt;
  }
  auto content = OpenFormed(_key, _epoch, _writer, PIECE_FORM, _chunk);
  if (!content || content->size() != _layout.pieceBytes[_piece])
  {
    return std::nullopt;
  }
  const std::uint64_t start =
    std::accumulate(_layout.pieceBytes.begin(), _layout.pieceBytes.begin() + static_cast<std::ptrdiff_t>(_piece), std::uint64_t{0});
  const std::uint64_t left = _layout.contentBytes > start ? _layout.contentBytes - start : 0;
  content->resize(static_cast<std::size_t>(std::min<std::uint64_t>(left, content->size())));
  return content;
}

} // namespace Neuron::RuntimeServiceCore
