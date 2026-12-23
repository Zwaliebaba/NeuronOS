// Encoding/BackupDesk.cpp
#include "pch.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/BackupLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskServeMachine>& _asked) noexcept
{
  Describe(_archive, _asked.machine);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskStopServing>& _asked) noexcept
{
  DescribeName(_archive, _asked.machine);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskServed>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<ServingChanged>& /*_changed*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServedListed>& _listed) noexcept
{
  Describe(_archive, _listed.nodeKeys);
  Describe(_archive, _listed.served);
}

template <> struct LastNumber<BackupStanding>
{
  static constexpr BackupStanding VALUE = BackupStanding::Failed;
};

template <> struct LastNumber<BackupTrouble>
{
  static constexpr BackupTrouble VALUE = BackupTrouble::StoreFailed;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskNameNode>& _asked) noexcept
{
  Describe(_archive, _asked.node);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskForgetNode>& _asked) noexcept
{
  DescribeName(_archive, _asked.node);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskBackupState>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskBackUpNow>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<NodesChanged>& /*_changed*/) noexcept {}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<BackupBegun>& /*_begun*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupState>& _state) noexcept
{
  DescribeNamedNodes(_archive, _state.nodes);
  _archive.Enumerated(_state.standing);
  _archive.Enumerated(_state.trouble);
  _archive.U64(_state.doneGeneration);
  _archive.U64(_state.doneAtNanoseconds);
  _archive.Require((_state.doneGeneration == 0) == (_state.doneAtNanoseconds == 0), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupBook>& _book) noexcept
{
  DescribeNamedNodes(_archive, _book.nodes);
  _archive.U64(_book.generation);
  _archive.Optional(_book.lastManifest, [&_archive](auto& _name) { DescribeName(_archive, _name); });
  _archive.Require((_book.generation == 0) == !_book.lastManifest.has_value(), EncodingFault::Contradiction);
  _archive.U64(_book.doneGeneration);
  _archive.U64(_book.doneAtNanoseconds);
  _archive.Require(_book.doneGeneration <= _book.generation && (_book.doneGeneration == 0) == (_book.doneAtNanoseconds == 0),
                   EncodingFault::Contradiction);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupBook(const BackupBook& _book) noexcept
{
  return WriteRecord(_book, BACKUP_BOOK_VERSION, BACKUP_BOOK_BYTES_MAX);
}

std::expected<BackupBook, EncodingFault> ReadBackupBook(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<BackupBook>(_bytes, BACKUP_BOOK_VERSION, BACKUP_BOOK_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupRequest>& _request) noexcept
{
  DescribeChoice(_archive, _request);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupResult>& _result) noexcept
{
  DescribeChoice(_archive, _result);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupRequest(const BackupRequest& _request) noexcept
{
  return WriteRecord(_request, BACKUP_REQUEST_VERSION, BACKUP_REQUEST_BYTES_MAX);
}

std::expected<BackupRequest, EncodingFault> ReadBackupRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<BackupRequest>(_bytes, BACKUP_REQUEST_VERSION, BACKUP_REQUEST_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupResult(const BackupResult& _result) noexcept
{
  return WriteRecord(_result, BACKUP_RESULT_VERSION, BACKUP_RESULT_BYTES_MAX);
}

std::expected<BackupResult, EncodingFault> ReadBackupResult(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<BackupResult>(_bytes, BACKUP_RESULT_VERSION, BACKUP_RESULT_BYTES_MAX);
}

} // namespace Neuron::Encoding
