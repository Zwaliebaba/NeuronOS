// RuntimeServiceCore/LargeContent.cpp
#include "pch.h"
#include "RuntimeServiceCore/LargeContent.h"

#include "Crypto/SecureWipe.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <utility>

namespace Neuron::RuntimeServiceCore
{

namespace
{

[[nodiscard]] std::ptrdiff_t Place(std::uint64_t _index) noexcept
{
  return static_cast<std::ptrdiff_t>(_index);
}

void Wipe(std::vector<std::uint8_t>& _bytes) noexcept
{
  Crypto::SecureWipe(_bytes.data(), _bytes.size());
}

} // namespace

const Encoding::ManifestChunk* SealedAnew::Find(const Crypto::Hash256& _old, const Crypto::Hash256& _epoch,
                                                const Crypto::Hash256& _writer) const noexcept
{
  const auto found = m_kept.find(_old);
  return found != m_kept.end() && found->second.epoch == _epoch && found->second.writer == _writer ? &found->second : nullptr;
}

void SealedAnew::Keep(const Crypto::Hash256& _old, const Encoding::ManifestChunk& _new) noexcept
{
  if (m_kept.size() >= KEPT_MAX && !m_kept.contains(_old))
  {
    m_kept.clear();
  }
  m_kept.insert_or_assign(_old, _new);
}

LargeContent::LargeContent(std::vector<std::uint8_t> _content, const Crypto::CutBounds& _bounds) noexcept
  : m_bounds(_bounds),
    m_contentBytes(_content.size())
{
  if (!_content.empty())
  {
    m_parts.push_back({.chunk = std::nullopt, .open = std::move(_content)});
  }
}

std::optional<LargeContent> LargeContent::FromLayout(BlobLayout _layout, std::span<const Encoding::ManifestChunk> _pieces,
                                                     const Crypto::CutBounds& _bounds) noexcept
{
  if (_layout.pieceBytes.size() != _pieces.size() || _layout.contentBytes > LARGE_CONTENT_BYTES_MAX)
  {
    return std::nullopt;
  }
  std::optional<LargeContent> content;
  content.emplace(std::vector<std::uint8_t>{}, _bounds);
  content->m_contentBytes = _layout.contentBytes;
  std::uint64_t left = _layout.contentBytes;
  for (std::size_t index = 0; index < _pieces.size(); ++index)
  {
    const std::uint64_t held = std::min<std::uint64_t>(left, _layout.pieceBytes[index]);
    left -= held;
    // The last one with content in it may be cut where it is for want of more, which nobody noted.
    content->m_parts.push_back({.chunk = _pieces[index],
                                .pieceBytes = _layout.pieceBytes[index],
                                .contentBytes = held,
                                .isCutByEnd = held != 0 && left == 0,
                                .open = {}});
  }
  content->m_cut.emplace(_layout.cutSecret, _bounds);
  content->m_cutSecret = std::move(_layout.cutSecret);
  return content;
}

LargeContent::~LargeContent()
{
  for (Part& part : m_parts)
  {
    Wipe(part.open);
  }
  for (Opened& opened : m_opened)
  {
    Wipe(opened.piece);
  }
}

const LargeContent::Opened* LargeContent::FindOpened(const Crypto::Hash256& _name) const noexcept
{
  const auto found = std::ranges::find(m_opened, _name, &Opened::name);
  return found != m_opened.end() ? &*found : nullptr;
}

std::optional<Encoding::ManifestChunk> LargeContent::MissingToRead(std::uint64_t _offsetBytes, std::uint32_t _byteCount) const noexcept
{
  const std::uint64_t end = _offsetBytes + std::min<std::uint64_t>(_byteCount, CONTENT_PART_BYTES_MAX);
  std::uint64_t start = 0;
  for (const Part& part : m_parts)
  {
    if (part.chunk && start < end && start + part.contentBytes > _offsetBytes && FindOpened(part.chunk->address) == nullptr)
    {
      return part.chunk;
    }
    start += part.chunk ? part.contentBytes : part.open.size();
  }
  return std::nullopt;
}

std::optional<Encoding::ManifestChunk> LargeContent::MissingInside(std::uint64_t _offsetBytes) const noexcept
{
  std::uint64_t start = 0;
  for (const Part& part : m_parts)
  {
    if (part.chunk && start < _offsetBytes && _offsetBytes < start + part.contentBytes)
    {
      return FindOpened(part.chunk->address) == nullptr ? part.chunk : std::nullopt;
    }
    start += part.chunk ? part.contentBytes : part.open.size();
  }
  return std::nullopt;
}

std::optional<Encoding::ManifestChunk> LargeContent::MissingToReplace(std::uint64_t _offsetBytes,
                                                                      std::uint64_t _removedBytes) const noexcept
{
  const auto first = MissingInside(_offsetBytes);
  return first ? first : MissingInside(_offsetBytes + _removedBytes);
}

bool LargeContent::TakePiece(const Encoding::ManifestChunk& _named, const EpochKey& _key, std::span<const std::uint8_t> _chunk) noexcept
{
  const auto part = std::ranges::find_if(m_parts, [&_named](const Part& _part) { return _part.chunk == _named; });
  auto piece = part != m_parts.end() ? OpenPiece(_key, _named.epoch, _named.writer, part->pieceBytes, _chunk) : std::nullopt;
  if (!piece)
  {
    return false;
  }
  if (FindOpened(_named.address) == nullptr)
  {
    m_openedBytes += piece->size();
    while (m_openedBytes > OPENED_BYTES_MAX && !m_opened.empty())
    {
      m_openedBytes -= m_opened.front().piece.size();
      Wipe(m_opened.front().piece);
      m_opened.pop_front();
    }
    m_opened.push_back({.name = _named.address, .piece = std::move(*piece)});
  }
  return true;
}

std::vector<std::uint8_t> LargeContent::Read(std::uint64_t _offsetBytes, std::uint32_t _byteCount) const noexcept
{
  std::vector<std::uint8_t> bytes;
  const std::uint64_t end = _offsetBytes + std::min<std::uint64_t>(_byteCount, CONTENT_PART_BYTES_MAX);
  std::uint64_t start = 0;
  for (const Part& part : m_parts)
  {
    const std::uint64_t size = part.chunk ? part.contentBytes : part.open.size();
    const std::uint64_t from = std::max(start, _offsetBytes);
    const std::uint64_t to = std::min(start + size, end);
    if (from < to)
    {
      const Opened* const opened = part.chunk ? FindOpened(part.chunk->address) : nullptr;
      if (part.chunk && opened == nullptr)
      {
        return bytes; // it was missing, and whoever asks was told so
      }
      const std::vector<std::uint8_t>& held = part.chunk ? opened->piece : part.open;
      bytes.insert(bytes.end(), held.begin() + Place(from - start), held.begin() + Place(to - start));
    }
    start += size;
  }
  return bytes;
}

void LargeContent::DropPadding() noexcept
{
  std::erase_if(m_parts, [](const Part& _part) { return _part.chunk && _part.contentBytes == 0; });
  if (!m_parts.empty() && m_parts.back().chunk && m_parts.back().isCutByEnd)
  {
    m_parts.back().hasToBeOpened = true;
  }
}

void LargeContent::Open(std::size_t _part, std::span<const std::uint8_t> _piece) noexcept
{
  Part& part = m_parts[_part];
  part.open.assign(_piece.begin(), _piece.begin() + Place(part.contentBytes));
  part.chunk.reset();
  part.hasToBeOpened = false;
  if (std::exchange(part.isCutByEnd, false))
  {
    DropPadding();
  }
  Join();
}

void LargeContent::OpenInside(std::uint64_t _offsetBytes) noexcept
{
  std::uint64_t start = 0;
  for (std::size_t index = 0; index < m_parts.size(); ++index)
  {
    const Part& part = m_parts[index];
    if (part.chunk && start < _offsetBytes && _offsetBytes < start + part.contentBytes)
    {
      if (const Opened* const opened = FindOpened(part.chunk->address))
      {
        Open(index, opened->piece);
      }
      return;
    }
    start += part.chunk ? part.contentBytes : part.open.size();
  }
}

void LargeContent::Join() noexcept
{
  std::erase_if(m_parts, [](const Part& _part) { return !_part.chunk && _part.open.empty(); });
  for (std::size_t index = 1; index < m_parts.size();)
  {
    Part& before = m_parts[index - 1];
    Part& part = m_parts[index];
    if (before.chunk || part.chunk)
    {
      ++index;
      continue;
    }
    before.open.insert(before.open.end(), part.open.begin(), part.open.end());
    Wipe(part.open);
    m_parts.erase(m_parts.begin() + Place(index));
  }
}

void LargeContent::Replace(std::uint64_t _offsetBytes, std::uint64_t _removedBytes, std::span<const std::uint8_t> _bytes) noexcept
{
  const std::uint64_t end = _offsetBytes + _removedBytes;
  if (end < _offsetBytes || end > m_contentBytes || MissingToReplace(_offsetBytes, _removedBytes))
  {
    return; // whoever asks has looked
  }
  if (_removedBytes == 0 && _bytes.empty())
  {
    return;
  }
  m_pending.reset();
  m_layout.reset();
  OpenInside(_offsetBytes);
  OpenInside(end);
  if (_bytes.size() != _removedBytes || end == m_contentBytes)
  {
    DropPadding();
  }

  std::uint64_t start = 0;
  std::size_t place = m_parts.size(); // of the part the bytes go before, where there is none that they go into
  for (std::size_t index = 0; index < m_parts.size();)
  {
    Part& part = m_parts[index];
    const std::uint64_t size = part.chunk ? part.contentBytes : part.open.size();
    const std::uint64_t from = std::max(start, _offsetBytes);
    const std::uint64_t to = std::min(start + size, end);
    if (start >= _offsetBytes)
    {
      place = std::min(place, index);
    }
    start += size;
    if (part.chunk && size != 0 && from < to)
    {
      m_parts.erase(m_parts.begin() + Place(index)); // all of it: one that is cut into was opened
      continue;
    }
    if (from < to)
    {
      const std::uint64_t first = start - size;
      part.open.erase(part.open.begin() + Place(from - first), part.open.begin() + Place(to - first));
    }
    ++index;
  }
  place = std::min(place, m_parts.size());
  if (!_bytes.empty())
  {
    // The bytes after the removed ones moved up, so what is left of a part that was cut into may lie on both sides.
    std::uint64_t before = 0;
    bool isPlaced = false;
    for (std::size_t index = 0; index < m_parts.size() && !isPlaced; ++index)
    {
      Part& part = m_parts[index];
      if (!part.chunk && before <= _offsetBytes && _offsetBytes <= before + part.open.size())
      {
        part.open.insert(part.open.begin() + Place(_offsetBytes - before), _bytes.begin(), _bytes.end());
        isPlaced = true;
      }
      before += part.chunk ? part.contentBytes : part.open.size();
    }
    if (!isPlaced)
    {
      m_parts.insert(m_parts.begin() + Place(place), Part{.chunk = std::nullopt, .open = {_bytes.begin(), _bytes.end()}});
    }
  }
  m_contentBytes = m_contentBytes - _removedBytes + _bytes.size();
  Join();
}

std::uint64_t LargeContent::OpenBytes() const noexcept
{
  std::uint64_t bytes = 0;
  for (const Part& part : m_parts)
  {
    bytes += part.open.size();
  }
  return bytes;
}

void LargeContent::SetWriter(const EpochKey& _key, const Crypto::Hash256& _object, const Crypto::Hash256& _epoch,
                             const Crypto::Hash256& _writer) noexcept
{
  if (!m_cutSecret)
  {
    Crypto::DeriveCutSecret(_key.View(), _object, m_cutSecret.emplace());
    m_cut.emplace(*m_cutSecret, m_bounds);
  }
  m_writerKey.emplace(_key, _epoch, _writer);
  m_epoch = _epoch;
  m_writer = _writer;
  m_pending.reset();
  m_layout.reset();
}

bool LargeContent::IsOfWriter(const Encoding::ManifestChunk& _chunk) const noexcept
{
  return _chunk.epoch == m_epoch && _chunk.writer == m_writer;
}

LargeContent::Step LargeContent::SealSome(const SealedAnew& _anew) noexcept
{
  return Next(_anew, false);
}

LargeContent::Step LargeContent::SealAll(const SealedAnew& _anew) noexcept
{
  return Next(_anew, true);
}

LargeContent::Step LargeContent::Next(const SealedAnew& _anew, bool _isAll) noexcept
{
  m_pending.reset();
  if (!m_cut || !m_writerKey)
  {
    return CannotSettle{};
  }
  for (std::size_t index = 0; index < m_parts.size();)
  {
    Part& part = m_parts[index];
    if (!part.chunk)
    {
      const bool isEnd = index + 1 == m_parts.size();
      if (isEnd && !_isAll && part.open.size() < m_bounds.pieceBytesMax)
      {
        break; // where it is cut may depend on what is still written behind it
      }
      if (auto step = CutOpen(index, isEnd))
      {
        return std::move(*step);
      }
      continue;
    }
    const bool isAnew = !part.hasToBeOpened && _isAll && !IsOfWriter(*part.chunk);
    if (!part.hasToBeOpened && !isAnew)
    {
      ++index;
      continue;
    }
    if (const auto* const anew = isAnew ? _anew.Find(part.chunk->address, m_epoch, m_writer) : nullptr)
    {
      part.chunk = *anew;
      ++index;
      continue;
    }
    const Opened* const opened = FindOpened(part.chunk->address);
    if (opened == nullptr)
    {
      return NeedsPiece{.named = *part.chunk};
    }
    if (isAnew)
    {
      return SealPart(opened->piece, {.part = index,
                                      .anewOf = part.chunk->address,
                                      .pieceBytes = part.pieceBytes,
                                      .contentBytes = part.contentBytes,
                                      .isCutByEnd = part.isCutByEnd});
    }
    Open(index, opened->piece);
    index = 0; // it may have joined the part before it
  }
  return _isAll ? SealPaddingOrLayout() : Settled{};
}

std::optional<LargeContent::Step> LargeContent::CutOpen(std::size_t _part, bool _isEnd) noexcept
{
  if (!m_cut)
  {
    return CannotSettle{};
  }
  std::vector<std::uint8_t>& open = m_parts[_part].open;
  const std::uint64_t held = open.size();
  // One byte more than there are, which decides nothing: the cut is certain unless it falls behind that byte.
  open.push_back(0);
  std::uint64_t size = m_cut->PieceBytes(open);
  open.pop_back();
  if (size <= held)
  {
    return SealPart(std::span<const std::uint8_t>(open).first(static_cast<std::size_t>(size)),
                    {.part = _part, .anewOf = std::nullopt, .pieceBytes = static_cast<std::uint32_t>(size), .contentBytes = size});
  }
  if (_isEnd)
  {
    // The padding follows, and the last piece of content takes the first of it in.
    std::vector<std::uint8_t> bytes = open;
    const std::uint64_t padding = Crypto::PaddedBytes(m_contentBytes) - m_contentBytes;
    if (!AppendPadding(bytes, 0, std::min<std::uint64_t>(padding, m_bounds.pieceBytesMax + 1 - held)))
    {
      return CannotSettle{};
    }
    size = m_cut->PieceBytes(bytes);
    Step step = SealPart(
      std::span<const std::uint8_t>(bytes).first(static_cast<std::size_t>(size)),
      {.part = _part, .anewOf = std::nullopt, .pieceBytes = static_cast<std::uint32_t>(size), .contentBytes = held, .isCutByEnd = true});
    Wipe(bytes);
    return step;
  }
  // No cut before the next piece began, so that one begins elsewhere now.
  const Part& next = m_parts[_part + 1];
  if (next.chunk && next.contentBytes == 0)
  {
    DropPadding();
    return std::nullopt;
  }
  const Opened* const opened = next.chunk ? FindOpened(next.chunk->address) : nullptr;
  if (opened == nullptr)
  {
    return next.chunk ? Step{NeedsPiece{.named = *next.chunk}} : Step{CannotSettle{}};
  }
  Open(_part + 1, opened->piece);
  return std::nullopt;
}

LargeContent::Step LargeContent::SealPaddingOrLayout() noexcept
{
  if (!m_cut || !m_cutSecret || !m_writerKey)
  {
    return CannotSettle{};
  }
  std::uint64_t pieceBytes = 0;
  for (const Part& part : m_parts)
  {
    pieceBytes += part.pieceBytes;
  }
  const std::uint64_t padded = pieceBytes - m_contentBytes;
  const std::uint64_t padding = Crypto::PaddedBytes(m_contentBytes) - m_contentBytes;
  if (padded < padding)
  {
    std::vector<std::uint8_t> bytes;
    if (!AppendPadding(bytes, padded, std::min<std::uint64_t>(padding - padded, m_bounds.pieceBytesMax)))
    {
      return CannotSettle{};
    }
    const std::size_t size = m_cut->PieceBytes(bytes);
    return SealPart(std::span<const std::uint8_t>(bytes).first(size),
                    {.part = m_parts.size(), .anewOf = std::nullopt, .pieceBytes = static_cast<std::uint32_t>(size), .contentBytes = 0});
  }
  if (m_layout)
  {
    return Settled{};
  }
  BlobLayout layout;
  std::ranges::copy(m_cutSecret->View(), layout.cutSecret.Fill().begin());
  layout.contentBytes = m_contentBytes;
  for (const Part& part : m_parts)
  {
    layout.pieceBytes.push_back(part.pieceBytes);
  }
  auto chunk = SealLayout(*m_writerKey, layout);
  if (!chunk)
  {
    return CannotSettle{};
  }
  m_pending = Pending{};
  return NeedsKept{.chunk = std::move(*chunk)};
}

LargeContent::Step LargeContent::SealPart(std::span<const std::uint8_t> _piece, const Pending& _pending) noexcept
{
  auto chunk = m_writerKey ? SealPiece(*m_writerKey, _piece) : std::nullopt;
  if (!chunk)
  {
    return CannotSettle{};
  }
  m_pending = _pending;
  return NeedsKept{.chunk = std::move(*chunk)};
}

bool LargeContent::AppendPadding(std::vector<std::uint8_t>& _bytes, std::uint64_t _offsetBytes, std::uint64_t _byteCount) const noexcept
{
  // It is drawn in blocks of 64 bytes, and the first of them may begin before the offset.
  const std::uint64_t within = _offsetBytes % 64;
  std::vector<std::uint8_t> padding(static_cast<std::size_t>(within + _byteCount));
  if (!m_cut || !m_cut->Pad(_offsetBytes - within, padding))
  {
    return false;
  }
  _bytes.insert(_bytes.end(), padding.begin() + Place(within), padding.end());
  return true;
}

void LargeContent::OnKept(const Crypto::Hash256& _name, SealedAnew& _anew) noexcept
{
  if (!m_pending)
  {
    return;
  }
  const Pending pending = *m_pending;
  m_pending.reset();
  const Encoding::ManifestChunk chunk{.address = _name, .epoch = m_epoch, .writer = m_writer};
  if (!pending.part)
  {
    m_layout = chunk;
    return;
  }
  m_layout.reset();
  if (pending.anewOf)
  {
    _anew.Keep(*pending.anewOf, chunk);
    m_parts[*pending.part].chunk = chunk;
    return;
  }
  if (*pending.part < m_parts.size())
  {
    std::vector<std::uint8_t>& open = m_parts[*pending.part].open;
    open.erase(open.begin(), open.begin() + Place(pending.contentBytes));
  }
  m_parts.insert(m_parts.begin() + Place(*pending.part), Part{.chunk = chunk,
                                                              .pieceBytes = pending.pieceBytes,
                                                              .contentBytes = pending.contentBytes,
                                                              .isCutByEnd = pending.isCutByEnd,
                                                              .open = {}});
  std::erase_if(m_parts, [](const Part& _part) { return !_part.chunk && _part.open.empty(); });
}

std::vector<Encoding::ManifestChunk> LargeContent::Chunks() const noexcept
{
  std::vector<Encoding::ManifestChunk> chunks;
  if (m_layout)
  {
    chunks.push_back(*m_layout);
  }
  for (const Part& part : m_parts)
  {
    if (part.chunk)
    {
      chunks.push_back(*part.chunk);
    }
  }
  return chunks;
}

} // namespace Neuron::RuntimeServiceCore
