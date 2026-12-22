// Encoding/CallRecord.cpp
#include "pch.h"
#include "Encoding/CallRecord.h"
#include "Encoding/CallLayouts.h"
#include "Encoding/SharedLayouts.h"
#include "CoreLibrary/LittleEndian.h"

#include <algorithm>
#include <array>

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CallRecord>& _call) noexcept
{
  DescribeName(_archive, _call.interfaceHash);
  _archive.U32(_call.operation);
  DescribeChoice(_archive, _call.purpose);
  _archive.Enumerated(_call.evidence);

  auto& route = _call.route;
  Describe(_archive, route.signer);
  const bool isFirstSend = std::holds_alternative<FirstSend>(_call.purpose);
  _archive.Implied(route.place, isFirstSend, [&_archive](auto& _place) { Describe(_archive, _place); });
  DescribeLogPosition(_archive, route.position);
  DescribeName(_archive, route.receiver);
  DescribeTime(_archive, route.signedAtNanoseconds);
  // The time left has the bounds of a time: it is not zero, and a clock can add it up.
  DescribeTime(_archive, route.timeLeftNanoseconds);
  _archive.U32(route.answerBytesMax);
  Describe(_archive, route.capability);
  DescribeCapabilities(_archive, route.passedHandles);
  _archive.Bytes(_call.values, 0, CALL_RECORD_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteCallRecord(const CallRecord& _call) noexcept
{
  return WriteRecord(_call, CALL_RECORD_VERSION, CALL_RECORD_BYTES_MAX);
}

std::expected<CallRecord, EncodingFault> ReadCallRecord(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<CallRecord>(_bytes, CALL_RECORD_VERSION, CALL_RECORD_BYTES_MAX);
}

std::expected<Crypto::Hash256, EncodingFault> FingerprintOf(const CallRecord& _call) noexcept
{
  LayoutWriter writer(CALL_RECORD_BYTES_MAX);
  DescribeVersion(writer, REQUEST_VERSION);
  DescribeName(writer, _call.interfaceHash);
  writer.U32(_call.operation);
  writer.Enumerated(_call.evidence);
  DescribeName(writer, _call.route.capability.object);
  writer.List(_call.route.passedHandles, 0, CALL_HANDLES_MAX,
              [&writer](const RemoteCapability& _handle) { DescribeName(writer, _handle.object); });
  writer.Bytes(_call.values, 0, CALL_RECORD_BYTES_MAX);
  const auto bytes = writer.Finish();
  if (!bytes)
  {
    return std::unexpected(bytes.error());
  }
  return Crypto::HashOf(Crypto::HashKind::Request, *bytes);
}

Crypto::Hash256 DeriveIntent(const Crypto::Hash256& _parentIntent, std::uint64_t _callIndex) noexcept
{
  std::array<std::uint8_t, Crypto::HASH256_BYTES + sizeof(std::uint64_t)> bytes{};
  std::ranges::copy(_parentIntent, bytes.begin());
  CoreLibrary::StoreLe64(bytes.data() + Crypto::HASH256_BYTES, _callIndex);
  return Crypto::HashOf(Crypto::HashKind::Intent, bytes);
}

} // namespace Neuron::Encoding
