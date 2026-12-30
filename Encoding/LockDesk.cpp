// Encoding/LockDesk.cpp
#include "pch.h"
#include "Encoding/LockDesk.h"
#include "Encoding/DeviceLockLayouts.h"
#include "Encoding/Layout.h"

#include <optional>

namespace Neuron::Encoding
{

template <> struct LastNumber<LockStanding>
{
  static constexpr LockStanding VALUE = LockStanding::Locked;
};

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskLockState>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskUnlock>& _asked) noexcept
{
  _archive.Enumerated(_asked.kind);
  _archive.Bytes(_asked.typed, 0, LOCK_TYPED_BYTES_MAX);
  _archive.Require(_asked.typed.empty() || _asked.typed.size() >= LOCK_TYPED_BYTES_MIN, EncodingFault::SizeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LockStateShown>& _state) noexcept
{
  _archive.Enumerated(_state.standing);
  std::optional<DeviceLockKind> previous;
  _archive.List(_state.waysIn, 0, static_cast<std::size_t>(LastNumber<DeviceLockKind>::VALUE),
                [&_archive, &previous](auto& _kind)
                {
                  _archive.Enumerated(_kind);
                  _archive.Require(!previous || *previous < _kind, EncodingFault::NotInOrder);
                  previous = _kind;
                });
  _archive.Require((_state.standing == LockStanding::NoLock) == _state.waysIn.empty(), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<DeviceUnlocked>& /*_unlocked*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LockRequest>& _request) noexcept
{
  DescribeChoice(_archive, _request);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LockResult>& _result) noexcept
{
  DescribeChoice(_archive, _result);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteLockRequest(const LockRequest& _request) noexcept
{
  return WriteRecord(_request, LOCK_REQUEST_VERSION, LOCK_REQUEST_BYTES_MAX);
}

std::expected<LockRequest, EncodingFault> ReadLockRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<LockRequest>(_bytes, LOCK_REQUEST_VERSION, LOCK_REQUEST_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteLockResult(const LockResult& _result) noexcept
{
  return WriteRecord(_result, LOCK_RESULT_VERSION, LOCK_RESULT_BYTES_MAX);
}

std::expected<LockResult, EncodingFault> ReadLockResult(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<LockResult>(_bytes, LOCK_RESULT_VERSION, LOCK_RESULT_BYTES_MAX);
}

} // namespace Neuron::Encoding
