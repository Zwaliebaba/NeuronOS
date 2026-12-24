// Tests/EncodingTests/ServiceSampleValues.h
//
// The values Build/ServiceCallSamples.py writes in more than one call between the services, built in C++, and what the
// suites of those calls compare answers with.
#pragma once

#include "Encoding/PeerAddress.h"
#include "Encoding/ServiceAnswer.h"
#include "Encoding/ServiceParts.h"
#include "Tests/EncodingTests/SampleValues.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace Neuron::EncodingTests
{

inline constexpr std::uint64_t LATER_NANOSECONDS = START_NANOSECONDS + HOUR_NANOSECONDS;

[[nodiscard]] inline Encoding::Principal ThisDevice()
{
  return {.kind = Encoding::PrincipalKind::Device, .name = Name(0x11)};
}

[[nodiscard]] inline std::vector<std::uint8_t> SomeValues()
{
  return {5, 0, 0, 0};
}

[[nodiscard]] inline Encoding::RemoteCapability PlainCapability()
{
  return {.object = Name(0x73), .delegation = {}};
}
[[nodiscard]] inline Encoding::RemoteCapability DelegatedCapability()
{
  return {.object = Name(0x74), .delegation = Encoding::Delegation{.token = Name(0x75), .hostingDecision = Name(0x76)}};
}

[[nodiscard]] inline Encoding::GrantedCapability Granted()
{
  return {.capability = PlainCapability(), .rights = Encoding::RIGHT_READ | Encoding::RIGHT_WRITE, .expiresAtNanoseconds = {}};
}
[[nodiscard]] inline Encoding::GrantedCapability GrantedUntil()
{
  return {.capability = DelegatedCapability(), .rights = Encoding::RIGHT_INVOKE, .expiresAtNanoseconds = LATER_NANOSECONDS};
}

[[nodiscard]] inline std::vector<Encoding::KeptValue> TwoKeptValues()
{
  return {{.name = Name(0x01), .bytes = {0x0a}}, {.name = Name(0x02), .bytes = {}}};
}

[[nodiscard]] inline Encoding::ServedIntent Served()
{
  return {
    .intent = Name(0x72), .caller = ThisDevice(), .fingerprint = Name(0x78), .endsAtNanoseconds = LATER_NANOSECONDS, .reply = {0x0b, 0x0c}};
}

[[nodiscard]] inline Encoding::ChainEntry SomeChainEntry()
{
  return {.number = 8, .kind = Encoding::LinkKind::Call, .item = Name(0x48), .previous = Name(0x47)};
}

[[nodiscard]] inline Encoding::ChainStretch SomeStretch()
{
  return {.start = Link(7, 0x47),
          .items = {{.kind = Encoding::LinkKind::Call, .name = Name(0x48)}, {.kind = Encoding::LinkKind::Change, .name = Name(0x49)}}};
}

[[nodiscard]] inline Encoding::SignedRecord SignedEvent()
{
  return {.record = {0x21, 0x22}, .signatures = {0x23}};
}

[[nodiscard]] inline std::vector<Encoding::HostCandidate> TwoHosts()
{
  return {{.device = Name(0x11), .role = Encoding::DeviceRole::Home, .nodePlace = {}, .isThisDevice = true, .isReachable = true},
          {.device = Name(0x14),
           .role = Encoding::DeviceRole::Node,
           .nodePlace = Encoding::NodePlace::Rented,
           .isThisDevice = false,
           .isReachable = false,
           .latencyMicroseconds = 21'000}};
}

/// Port 4433 of 192.0.2.1, held IPv4-mapped.
[[nodiscard]] inline Encoding::PeerAddress SomeAddress()
{
  return {.ipv6 = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 192, 0, 2, 1}, .portNumber = 4433};
}

/// An answer that says that the effect is done, with these results.
template <class Answer, class Results> [[nodiscard]] Answer Done(Results _results)
{
  Answer answer;
  answer.results = std::move(_results);
  return answer;
}

/// An answer that says that there is no effect, and why.
template <class Answer> [[nodiscard]] Answer NotDone(PCode::Outcome _outcome, std::uint32_t _detail)
{
  Answer answer;
  answer.outcome = _outcome;
  answer.detail = _detail;
  return answer;
}

[[nodiscard]] constexpr std::uint32_t DetailNumber(Encoding::ServiceDetail _detail) noexcept
{
  return static_cast<std::uint32_t>(_detail);
}
[[nodiscard]] constexpr std::uint32_t DetailNumber(PCode::Detail _detail) noexcept
{
  return static_cast<std::uint32_t>(_detail);
}

} // namespace Neuron::EncodingTests
