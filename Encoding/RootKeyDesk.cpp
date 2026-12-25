// Encoding/RootKeyDesk.cpp
#include "pch.h"
#include "Encoding/RootKeyDesk.h"
#include "Crypto/SecurityKeyAnswer.h"
#include "Crypto/SecurityKeySignature.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<RootKeySigns>
{
  static constexpr RootKeySigns VALUE = RootKeySigns::BackupPermit;
};

template <> struct LastNumber<RootKeyStage>
{
  static constexpr RootKeyStage VALUE = RootKeyStage::Failed;
};

template <> struct LastNumber<RootKeyTrouble>
{
  static constexpr RootKeyTrouble VALUE = RootKeyTrouble::NotKept;
};

template <class Archive> void DescribeAskNumber(Archive& _archive, typename Archive::template Field<std::uint64_t>& _number) noexcept
{
  _archive.U64(_number);
  _archive.Require(_number != 0, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskMakeRootKey>& _asked) noexcept
{
  DescribeAskNumber(_archive, _asked.number);
  _archive.Flag(_asked.isUnsureAllowed);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskSignWithRootKey>& _asked) noexcept
{
  DescribeAskNumber(_archive, _asked.number);
  DescribeName(_archive, _asked.rootKey);
  _archive.Enumerated(_asked.kind);
  _archive.Bytes(_asked.record, 1, KEY_EVENT_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskGoOnWithRootKey>& _asked) noexcept
{
  DescribeAskNumber(_archive, _asked.number);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskGiveUpRootKey>& _asked) noexcept
{
  DescribeAskNumber(_archive, _asked.number);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskRootKeyProgress>& _asked) noexcept
{
  DescribeAskNumber(_archive, _asked.number);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskRootKeysHere>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RootKeyRequest>& _request) noexcept
{
  DescribeChoice(_archive, _request);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RootKeyProgress>& _progress) noexcept
{
  DescribeAskNumber(_archive, _progress.number);
  _archive.Enumerated(_progress.stage);
  _archive.Optional(_progress.rootKey, [&_archive](auto& _rootKey) { DescribeName(_archive, _rootKey); });
  _archive.U32(_progress.step);
  _archive.U32(_progress.stepCount);
  _archive.Optional(_progress.trouble, [&_archive](auto& _trouble) { _archive.Enumerated(_trouble); });
  _archive.Flag(_progress.isOtherUnknown);
  _archive.Flag(_progress.mayLeaveEntry);
  _archive.Optional(_progress.made, [&_archive](auto& _made) { Describe(_archive, _made); });
  _archive.Bytes(_progress.signatures, 0, ROOT_KEY_RESULT_BYTES_MAX);

  const bool isUnderWay = _progress.stage == RootKeyStage::Touch || _progress.stage == RootKeyStage::SwapKeys;
  const bool hasFailed = _progress.stage == RootKeyStage::Failed;
  const bool isDone = _progress.stage == RootKeyStage::Done;
  _archive.Require(!_progress.rootKey || _progress.stage == RootKeyStage::Touch, EncodingFault::Contradiction);
  _archive.Require(isUnderWay ? _progress.step != 0 && _progress.step <= _progress.stepCount
                              : _progress.step == 0 && _progress.stepCount == 0,
                   EncodingFault::Contradiction);
  _archive.Require(hasFailed == _progress.trouble.has_value(), EncodingFault::Contradiction);
  _archive.Require(hasFailed || (!_progress.isOtherUnknown && !_progress.mayLeaveEntry), EncodingFault::Contradiction);
  // One of the two with Done, and neither before it.
  _archive.Require(isDone ? _progress.made.has_value() == _progress.signatures.empty() : !_progress.made && _progress.signatures.empty(),
                   EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RootKeysHere>& _here) noexcept
{
  DescribeNames(_archive, _here.rootKeys, 0, ROOT_KEYS_HERE_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RootKeyResult>& _result) noexcept
{
  DescribeChoice(_archive, _result);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeptCredential>& _credential) noexcept
{
  _archive.Bytes(_credential.id, 1, Crypto::CREDENTIAL_ID_BYTES_MAX);
  _archive.Bytes(_credential.publicKey, Crypto::SECURITY_KEY_PUBLIC_KEY_BYTES, Crypto::SECURITY_KEY_PUBLIC_KEY_BYTES);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RootKeyBook>& _book) noexcept
{
  _archive.List(_book.keys, 0, ROOT_KEY_BOOK_KEYS_MAX,
                [&_archive](auto& _key)
                {
                  Describe(_archive, _key.signing);
                  _archive.Optional(_key.recovery, [&_archive](auto& _credential) { Describe(_archive, _credential); });
                  _archive.Optional(_key.unlocking, [&_archive](auto& _credential) { Describe(_archive, _credential); });
                  _archive.Flag(_key.isNew);
                  // One that was made here has all three.
                  _archive.Require(!_key.isNew || (_key.recovery && _key.unlocking), EncodingFault::Contradiction);
                });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRootKeyRequest(const RootKeyRequest& _request) noexcept
{
  return WriteRecord(_request, ROOT_KEY_REQUEST_VERSION, ROOT_KEY_REQUEST_BYTES_MAX);
}

std::expected<RootKeyRequest, EncodingFault> ReadRootKeyRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<RootKeyRequest>(_bytes, ROOT_KEY_REQUEST_VERSION, ROOT_KEY_REQUEST_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRootKeyResult(const RootKeyResult& _result) noexcept
{
  return WriteRecord(_result, ROOT_KEY_RESULT_VERSION, ROOT_KEY_RESULT_BYTES_MAX);
}

std::expected<RootKeyResult, EncodingFault> ReadRootKeyResult(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<RootKeyResult>(_bytes, ROOT_KEY_RESULT_VERSION, ROOT_KEY_RESULT_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRootKeyBook(const RootKeyBook& _book) noexcept
{
  return WriteRecord(_book, ROOT_KEY_BOOK_VERSION, ROOT_KEY_BOOK_BYTES_MAX);
}

std::expected<RootKeyBook, EncodingFault> ReadRootKeyBook(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<RootKeyBook>(_bytes, ROOT_KEY_BOOK_VERSION, ROOT_KEY_BOOK_BYTES_MAX);
}

} // namespace Neuron::Encoding
