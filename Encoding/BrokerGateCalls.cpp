// Encoding/BrokerGateCalls.cpp
#include "pch.h"
#include "Encoding/BrokerGateCalls.h"
#include "Encoding/ServiceLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PeerAddress>& _address) noexcept
{
  for (auto& octet : _address.ipv6)
  {
    _archive.U8(octet);
  }
  _archive.U16(_address.portNumber);
  _archive.Require(_address.portNumber != 0, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SendDatagrams>& _send) noexcept
{
  Describe(_archive, _send.address);
  _archive.List(_send.datagrams, 1, GATE_DATAGRAMS_MAX,
                [&_archive](auto& _datagram) { _archive.Bytes(_datagram, 1, GATE_DATAGRAM_BYTES_MAX); });
}

template <class Archive> void DescribePlaceName(Archive& _archive, typename Archive::template Field<PlaceName>& _place) noexcept
{
  for (auto& octet : _place)
  {
    _archive.U8(octet);
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<WaitAtPlace>& _wait) noexcept
{
  DescribePlaceName(_archive, _wait.place);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskForPlace>& _ask) noexcept
{
  DescribePlaceName(_archive, _ask.place);
}

template <class Archive> void Describe(Archive&, typename Archive::template Field<LeavePlaces>&) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PlaceAnswered>& _answered) noexcept
{
  DescribePlaceName(_archive, _answered.place);
  Describe(_archive, _answered.address);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<MessageArrived>& _arrived) noexcept
{
  Describe(_archive, _arrived.address);
  _archive.List(_arrived.datagrams, 1, GATE_DATAGRAMS_MAX,
                [&_archive](auto& _datagram) { _archive.Bytes(_datagram, 1, GATE_DATAGRAM_BYTES_MAX); });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBrokerToGate(const BrokerToGate& _request) noexcept
{
  return WriteServiceRequest(_request);
}

std::expected<BrokerToGate, EncodingFault> ReadBrokerToGate(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceRequest<BrokerToGate>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBrokerToGateAnswer(const BrokerToGateAnswer& _answer) noexcept
{
  return WriteServiceAnswer(_answer);
}

std::expected<BrokerToGateAnswer, EncodingFault> ReadBrokerToGateAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceAnswer<BrokerToGateAnswer>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteGateToBroker(const GateToBroker& _request) noexcept
{
  return WriteServiceRequest(_request);
}

std::expected<GateToBroker, EncodingFault> ReadGateToBroker(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceRequest<GateToBroker>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteGateToBrokerAnswer(const GateToBrokerAnswer& _answer) noexcept
{
  return WriteServiceAnswer(_answer);
}

std::expected<GateToBrokerAnswer, EncodingFault> ReadGateToBrokerAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceAnswer<GateToBrokerAnswer>(_bytes);
}

} // namespace Neuron::Encoding
