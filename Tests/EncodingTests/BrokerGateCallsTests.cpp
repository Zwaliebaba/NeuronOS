// Tests/EncodingTests/BrokerGateCallsTests.cpp: the calls between the identity broker and the network gate.
#include "pch.h"
#include "Encoding/BrokerGateCalls.h"
#include "Tests/EncodingTests/ServiceSamples.h"
#include "Tests/EncodingTests/ServiceSampleValues.h"

#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;

[[nodiscard]] std::vector<std::vector<std::uint8_t>> TwoDatagrams()
{
  return {{0x61, 0x62}, {0x63}};
}

} // namespace

TEST_CLASS(BrokerGateCallsTests)
{
public:
  TEST_METHOD(TheCallsAndTheirAnswersAreTheKnownBytes)
  {
    RequireSample(SAMPLE_SEND_DATAGRAMS,
                  Encoding::BrokerToGate{Encoding::SendDatagrams{.address = SomeAddress(), .datagrams = TwoDatagrams()}},
                  Encoding::WriteBrokerToGate, Encoding::ReadBrokerToGate);
    RequireSample(SAMPLE_DATAGRAMS_SENT, Done<Encoding::BrokerToGateAnswer>(Encoding::DatagramsSent{}), Encoding::WriteBrokerToGateAnswer,
                  Encoding::ReadBrokerToGateAnswer);
    RequireSample(SAMPLE_MESSAGE_ARRIVED,
                  Encoding::GateToBroker{Encoding::MessageArrived{.address = SomeAddress(), .datagrams = TwoDatagrams()}},
                  Encoding::WriteGateToBroker, Encoding::ReadGateToBroker);
    RequireSample(SAMPLE_MESSAGE_TAKEN, Done<Encoding::GateToBrokerAnswer>(Encoding::MessageTaken{}), Encoding::WriteGateToBrokerAnswer,
                  Encoding::ReadGateToBrokerAnswer);
  }

  TEST_METHOD(AnAddressHasAPort)
  {
    Encoding::MessageArrived arrived{.address = SomeAddress(), .datagrams = TwoDatagrams()};
    arrived.address.portNumber = 0;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteGateToBroker(arrived));
    RequireFault(EncodingFault::Contradiction,
                 Encoding::WriteBrokerToGate(Encoding::SendDatagrams{.address = arrived.address, .datagrams = TwoDatagrams()}));
  }

  TEST_METHOD(DatagramsHaveBytesAndNoMoreThanUdpCarries)
  {
    Encoding::MessageArrived arrived{.address = SomeAddress(), .datagrams = {{}}};
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteGateToBroker(arrived));
    arrived.datagrams[0].assign(Encoding::GATE_DATAGRAM_BYTES_MAX, 0);
    Assert::IsTrue(Encoding::WriteGateToBroker(arrived).has_value());
    arrived.datagrams[0].push_back(0);
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteGateToBroker(arrived));
  }

  TEST_METHOD(AMessageIsOneToSixtyFourDatagrams)
  {
    Encoding::MessageArrived arrived{.address = SomeAddress(), .datagrams = {}};
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteGateToBroker(arrived));
    arrived.datagrams.assign(Encoding::GATE_DATAGRAMS_MAX + 1, {0x61});
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteGateToBroker(arrived));
  }
};

} // namespace Neuron::EncodingTests
