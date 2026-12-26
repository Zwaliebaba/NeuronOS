// RuntimeServiceCore/AppContent.cpp
//
// What the runtime does for Apps/Nc/NcContent.h, the content of an object that one device decides, in parts (ADR-126).
// LargeContent.h says what has to be read and stored for it. Here that is asked for, one thing at a time.
#include "pch.h"
#include "Crypto/HashKind.h"
#include "Crypto/SecureWipe.h"
#include "RuntimeServiceCore/CallParts.h"
#include "RuntimeServiceCore/RuntimeCore.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCore
{
namespace
{

/// The places of the operations in the interface, which are part of its hash.
constexpr std::uint32_t CONTENT_SIZE = 0;
constexpr std::uint32_t CONTENT_READ = 1;
constexpr std::uint32_t CONTENT_REPLACE = 2;
/// What stands before the bytes of a replacement: the offset, how many are removed, and how many bytes there are.
constexpr std::size_t REPLACE_HEADER_BYTES = 8 + 8 + 4;

/// Whether the values of a call have the size that its operation's have.
[[nodiscard]] bool IsWellFormed(const Encoding::CallOut& _request) noexcept
{
  switch (_request.operation)
  {
  case CONTENT_SIZE:
    return _request.values.empty();
  case CONTENT_READ:
    return _request.values.size() == 8 + 4;
  case CONTENT_REPLACE:
    return _request.values.size() >= REPLACE_HEADER_BYTES &&
           U32At(_request.values, REPLACE_HEADER_BYTES - 4) == _request.values.size() - REPLACE_HEADER_BYTES;
  default:
    return false;
  }
}

} // namespace

void RuntimeCore::ContentCall(Serving& _serving) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  const Encoding::CallOut& request = _serving.callOut->request;
  if (!IsWellFormed(request))
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
    return;
  }
  if (_serving.stagedValue || (request.operation == CONTENT_REPLACE && !_serving.intent))
  {
    // It wrote through NcValue, or it is a read.
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::OutOfOrder));
    return;
  }
  if (request.operation == CONTENT_REPLACE && request.values.size() - REPLACE_HEADER_BYTES > CONTENT_PART_BYTES_MAX)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::TooLarge));
    return;
  }
  if (!_serving.content)
  {
    if (!_serving.base)
    {
      ReadBase(_serving);
      return;
    }
    if (_serving.base->large)
    {
      _serving.content = std::move(_serving.base->large);
      _serving.base->large.reset();
    }
    else
    {
      _serving.content.emplace(_serving.base->value, m_settings.cutBounds);
    }
  }
  if (request.operation == CONTENT_REPLACE)
  {
    ReplaceContent(_serving);
    return;
  }

  std::vector<std::uint8_t> values;
  if (request.operation == CONTENT_SIZE)
  {
    AppendU64(values, _serving.content->SizeBytes());
    AnswerCallOut(_serving, PCode::Outcome::Done, 0, std::move(values));
    return;
  }
  const std::uint64_t offset = U64At(request.values, 0);
  const std::uint32_t room = U32At(request.values, 8);
  std::vector<std::uint8_t> bytes;
  if (offset < _serving.content->SizeBytes())
  {
    if (const auto missing = _serving.content->MissingToRead(offset, room))
    {
      AskPiece(_serving, *missing);
      return;
    }
    bytes = _serving.content->Read(offset, room);
  }
  AppendU32(values, static_cast<std::uint32_t>(bytes.size()));
  values.insert(values.end(), bytes.begin(), bytes.end());
  AnswerCallOut(_serving, PCode::Outcome::Done, 0, std::move(values));
}

void RuntimeCore::ReplaceContent(Serving& _serving) noexcept
{
  if (!_serving.callOut || !_serving.content)
  {
    return;
  }
  LargeContent& content = *_serving.content;
  const std::vector<std::uint8_t>& values = _serving.callOut->request.values;
  const std::uint64_t offset = U64At(values, 0);
  const std::uint64_t removed = U64At(values, 8);
  const std::span<const std::uint8_t> bytes = std::span<const std::uint8_t>(values).subspan(REPLACE_HEADER_BYTES);
  if (offset > content.SizeBytes() || removed > content.SizeBytes() - offset)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
    return;
  }
  if (content.SizeBytes() - removed > LARGE_CONTENT_BYTES_MAX - bytes.size())
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::TooLarge));
    return;
  }
  // Room is made before the change and not after it, so a call that fails or runs out of time has changed nothing.
  if (content.OpenBytes() > m_settings.openContentBytesMax)
  {
    if (!content.HasWriter())
    {
      AskFor(_serving, Neighbor::Broker,
             Encoding::WriteRuntimeToBroker(Encoding::FindEpoch{.object = _serving.object, .epoch = std::nullopt}), What::Epoch);
      return;
    }
    if (!TakeStep(_serving, content.SealSome(m_sealedAnew)))
    {
      return;
    }
  }
  if (const auto missing = content.MissingToReplace(offset, removed))
  {
    AskPiece(_serving, *missing);
    return;
  }
  content.Replace(offset, removed, bytes);
  _serving.isContentChanged = _serving.isContentChanged || removed != 0 || !bytes.empty();
  AnswerCallOut(_serving, PCode::Outcome::Done, 0);
}

void RuntimeCore::ContinueContent(Serving& _serving) noexcept
{
  if (_serving.callOut)
  {
    ContinueCallOut(_serving);
    return;
  }
  if (_serving.stage == Stage::Sealing && _serving.content && TakeStep(_serving, _serving.content->SealAll(m_sealedAnew)))
  {
    CommitVersion(_serving, _serving.content->Chunks(), LARGE_CONTENT_VERSION);
  }
}

void RuntimeCore::AskPiece(Serving& _serving, const Encoding::ManifestChunk& _named) noexcept
{
  _serving.wantedPiece = _named;
  if (m_epochKeys.Find(_named.epoch) == nullptr)
  {
    AskFor(_serving, Neighbor::Broker,
           Encoding::WriteRuntimeToBroker(Encoding::FindEpoch{.object = _serving.object, .epoch = _named.epoch}), What::ReadPieceEpoch);
    return;
  }
  AskFor(_serving, Neighbor::Store,
         Encoding::WriteRuntimeToStore(
           Encoding::ReadItem{.kind = Encoding::StoredItemKind::Chunk, .name = _named.address, .object = _serving.object}),
         What::ReadPiece);
}

bool RuntimeCore::TakeStep(Serving& _serving, LargeContent::Step _step) noexcept
{
  if (const auto* const needed = std::get_if<LargeContent::NeedsPiece>(&_step))
  {
    AskPiece(_serving, needed->named);
    return false;
  }
  if (auto* const kept = std::get_if<LargeContent::NeedsKept>(&_step))
  {
    AskFor(_serving, Neighbor::Store,
           Encoding::WriteRuntimeToStore(Encoding::KeepChunk{.object = _serving.object, .chunk = std::move(kept->chunk)}), What::KeepChunk);
    return false;
  }
  if (std::holds_alternative<LargeContent::CannotSettle>(_step))
  {
    FailContent(_serving, PCode::Outcome::NotCommitted);
    return false;
  }
  return true;
}

std::uint32_t RuntimeCore::NotKeptDetailOf(std::span<const std::uint8_t> _record) noexcept
{
  const auto answer = Encoding::ReadRuntimeToStoreAnswer(_record);
  const auto notKept = static_cast<std::uint32_t>(Encoding::ServiceDetail::NotKept);
  return answer && answer->outcome == PCode::Outcome::NotAvailableOffline && answer->detail == notKept ? notKept : 0;
}

void RuntimeCore::FailContent(Serving& _serving, PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  _serving.wantedPiece.reset();
  if (_serving.callOut)
  {
    AnswerCallOut(_serving, _outcome, _detail);
    return;
  }
  if (_outcome == PCode::Outcome::NotAvailableOffline && !_serving.hasSentWrite)
  {
    FinishNone(_serving, _outcome, _detail);
    return;
  }
  FailToSeal(_serving);
}

void RuntimeCore::FetchPieces(Serving& _serving) noexcept
{
  if (!_serving.content)
  {
    return;
  }
  if (_serving.toFetch.empty())
  {
    CommitVersion(_serving, _serving.content->Chunks(), LARGE_CONTENT_VERSION);
    return;
  }
  AskFor(_serving, Neighbor::Store,
         Encoding::WriteRuntimeToStore(
           Encoding::ReadItem{.kind = Encoding::StoredItemKind::Chunk, .name = _serving.toFetch.back().address, .object = _serving.object}),
         What::FetchPiece);
}

void RuntimeCore::HandleContent(Serving& _serving, What _what, std::span<const std::uint8_t> _record) noexcept
{
  if (_what == What::FetchPiece)
  {
    if (!DoneResultsOf<Encoding::ItemRead>(Encoding::ReadRuntimeToStoreAnswer(_record)))
    {
      FailContent(_serving, PCode::Outcome::NotAvailableOffline, NotKeptDetailOf(_record));
      return;
    }
    _serving.toFetch.pop_back();
    FetchPieces(_serving);
    return;
  }
  if (!_serving.wantedPiece || !_serving.content)
  {
    return;
  }
  const Encoding::ManifestChunk named = *_serving.wantedPiece;
  if (_what == What::ReadPieceEpoch)
  {
    auto answer = Encoding::ReadRuntimeToBrokerAnswer(_record);
    auto* const epoch =
      answer && answer->outcome == PCode::Outcome::Done && answer->results ? std::get_if<Encoding::EpochFound>(&*answer->results) : nullptr;
    const bool isFound = epoch != nullptr && epoch->epoch == named.epoch;
    if (isFound)
    {
      m_epochKeys.Keep(epoch->epoch, epoch->key);
    }
    if (epoch != nullptr)
    {
      Crypto::SecureWipeObject(epoch->key);
    }
    if (!isFound)
    {
      FailContent(_serving, PCode::Outcome::NotAvailableOffline);
      return;
    }
    AskPiece(_serving, named);
    return;
  }
  const auto item = DoneResultsOf<Encoding::ItemRead>(Encoding::ReadRuntimeToStoreAnswer(_record));
  const EpochKey* const key = m_epochKeys.Find(named.epoch);
  if (item && key == nullptr)
  {
    AskPiece(_serving, named); // the key was dropped meanwhile, and is asked for again
    return;
  }
  if (!item || Crypto::HashOf(Crypto::HashKind::Chunk, item->bytes) != named.address ||
      !_serving.content->TakePiece(named, *key, item->bytes))
  {
    FailContent(_serving, PCode::Outcome::NotAvailableOffline, item ? 0 : NotKeptDetailOf(_record));
    return;
  }
  _serving.wantedPiece.reset();
  ContinueContent(_serving);
}

} // namespace Neuron::RuntimeServiceCore
