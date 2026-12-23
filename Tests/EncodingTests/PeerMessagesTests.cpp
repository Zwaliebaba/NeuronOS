// Tests/EncodingTests/PeerMessagesTests.cpp
#include "pch.h"
#include "Encoding/PeerMessages.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Bytes = std::vector<std::uint8_t>;

} // namespace

TEST_CLASS(PeerMessagesTests)
{
public:
  TEST_METHOD(RequestsOfEachKind)
  {
    Encoding::PeerCall call{.place = Encoding::ChainPlace{8, Name(0x61)}, .call = {1, 2}, .signatures = {3}, .credentials = {4, 5, 6}};
    RequireSample(SAMPLE_PEER_FIRST_SEND, Encoding::PeerRequest{call}, Encoding::WritePeerRequest, Encoding::ReadPeerRequest);
    call.place.reset();
    RequireSample(SAMPLE_PEER_READ, Encoding::PeerRequest{call}, Encoding::WritePeerRequest, Encoding::ReadPeerRequest);
    RequireSample(SAMPLE_PEER_STORE_MESSAGE, Encoding::PeerRequest{Encoding::PeerSync{5'000'000'000, {7, 8}}}, Encoding::WritePeerRequest,
                  Encoding::ReadPeerRequest);
    RequireSample(SAMPLE_PEER_KEY_ASK, Encoding::PeerRequest{Encoding::PeerKeyAsk{.object = Name(0x68), .epoch = Name(0xA2)}},
                  Encoding::WritePeerRequest, Encoding::ReadPeerRequest);
  }

  TEST_METHOD(AnswersOfEachKind)
  {
    RequireSample(SAMPLE_PEER_ANSWERED, Encoding::PeerAnswer{Encoding::PeerCallAnswer{{1, 2}, {4, 5, 6}}}, Encoding::WritePeerAnswer,
                  Encoding::ReadPeerAnswer);
    RequireSample(SAMPLE_PEER_STORE_ANSWERED, Encoding::PeerAnswer{Encoding::PeerSyncAnswer{PCode::Outcome::Done, 0, {9}}},
                  Encoding::WritePeerAnswer, Encoding::ReadPeerAnswer);
    RequireSample(SAMPLE_PEER_STORE_REFUSED, Encoding::PeerAnswer{Encoding::PeerSyncAnswer{PCode::Outcome::Rejected, 202, {}}},
                  Encoding::WritePeerAnswer, Encoding::ReadPeerAnswer);
    RequireSample(SAMPLE_PEER_KEY_GRANTED, Encoding::PeerAnswer{Encoding::PeerKeyAnswer{PCode::Outcome::Done, 0, {10, 11}}},
                  Encoding::WritePeerAnswer, Encoding::ReadPeerAnswer);
    RequireSample(SAMPLE_PEER_KEY_REFUSED, Encoding::PeerAnswer{Encoding::PeerKeyAnswer{PCode::Outcome::Rejected, 206, {}}},
                  Encoding::WritePeerAnswer, Encoding::ReadPeerAnswer);
    // A key is handed over with *done* and with nothing else.
    RequireFault(Encoding::EncodingFault::Contradiction,
                 Encoding::WritePeerAnswer(Encoding::PeerAnswer{Encoding::PeerKeyAnswer{PCode::Outcome::Done, 0, {}}}));
    RequireFault(Encoding::EncodingFault::Contradiction,
                 Encoding::WritePeerAnswer(Encoding::PeerAnswer{Encoding::PeerKeyAnswer{PCode::Outcome::Rejected, 206, {1}}}));
  }

  TEST_METHOD(ARequestThatAsksNothingIsRefused)
  {
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WritePeerRequest(Encoding::PeerCall{{}, {}, {3}, {4}}));
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WritePeerRequest(Encoding::PeerSync{1, {}}));
    RequireFault(EncodingFault::TimeOutOfRange, Encoding::WritePeerRequest(Encoding::PeerSync{0, {1}}));
    RequireFault(EncodingFault::SizeOutOfRange,
                 Encoding::WritePeerRequest(Encoding::PeerCall{{}, Bytes(Encoding::PEER_CALL_BYTES_MAX + 1), {3}, {4}}));
  }

  TEST_METHOD(AMessageComesOnlyWithWhatWasDone)
  {
    RequireFault(EncodingFault::Contradiction, Encoding::WritePeerAnswer(Encoding::PeerSyncAnswer{PCode::Outcome::Busy, 0, {1}}));
  }
};

} // namespace Neuron::EncodingTests
