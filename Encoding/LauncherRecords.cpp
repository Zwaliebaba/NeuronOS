// Encoding/LauncherRecords.cpp
#include "pch.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/Layout.h"

namespace Neuron::Encoding
{

namespace
{

/// An answer as a record: its one number.
struct AnswerNumber
{
  LauncherAnswer answer = LauncherAnswer::Done;
};

} // namespace

template <> struct LastNumber<InstallationProcess>
{
  static constexpr InstallationProcess VALUE = InstallationProcess::Screen;
};

template <> struct LastNumber<LauncherAnswer>
{
  static constexpr LauncherAnswer VALUE = LauncherAnswer::NoScreen;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NetworkAddress>& _address) noexcept
{
  for (auto& byte : _address.ipv6)
  {
    _archive.U8(byte);
  }
  _archive.U16(_address.portNumber);
  _archive.Require(_address.portNumber != 0, EncodingFault::UnknownNumber);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServiceStart>& _start) noexcept
{
  _archive.Enumerated(_start.service);
  _archive.Require(_start.service != InstallationProcess::Launcher, EncodingFault::Contradiction);
  // One bit for each process that has been named; the service itself counts as named.
  std::uint32_t named = 1u << static_cast<std::uint32_t>(_start.service);
  bool isFirst = true;
  _archive.List(_start.channels, 1, SERVICE_CHANNELS_MAX,
                [&_archive, &named, &isFirst](auto& _other)
                {
                  _archive.Enumerated(_other);
                  const std::uint32_t bit = 1u << (static_cast<std::uint32_t>(_other) & 31u);
                  _archive.Require(isFirst == (_other == InstallationProcess::Launcher) && (named & bit) == 0,
                                   EncodingFault::Contradiction);
                  named |= bit;
                  isFirst = false;
                });
  const auto describeAddress = [&_archive](auto& _address) { Describe(_archive, _address); };
  _archive.Implied(_start.ownAddress, _start.service == InstallationProcess::Gate, describeAddress);
  _archive.Optional(_start.peerAddress, describeAddress);
  _archive.Require(!_start.peerAddress || _start.service == InstallationProcess::Broker, EncodingFault::Contradiction);
}

template <class Archive> void DescribeNumber(Archive& _archive, typename Archive::template Field<std::uint64_t>& _number) noexcept
{
  _archive.U64(_number);
  _archive.Require(_number >= 1 && _number <= INSTANCE_NUMBER_MAX, EncodingFault::UnknownNumber);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LaunchInstance>& _start) noexcept
{
  DescribeNumber(_archive, _start.instance);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EndInstance>& _stop) noexcept
{
  DescribeNumber(_archive, _stop.instance);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskSecurityKeyProcess>& _ask) noexcept
{
  DescribeNumber(_archive, _ask.question);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LaunchIntake>& _start) noexcept
{
  DescribeNumber(_archive, _start.instance);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<InstanceProcessEnded>& _ended) noexcept
{
  DescribeNumber(_archive, _ended.instance);
  _archive.U32(_ended.exitStatus);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LauncherCall>& _call) noexcept
{
  DescribeChoice(_archive, _call);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AnswerNumber>& _number) noexcept
{
  _archive.Enumerated(_number.answer);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServiceCall>& _call) noexcept
{
  DescribeChoice(_archive, _call);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteServiceStart(const ServiceStart& _start) noexcept
{
  return WriteRecord(_start, SERVICE_START_VERSION, LAUNCHER_RECORD_BYTES_MAX);
}

std::expected<ServiceStart, EncodingFault> ReadServiceStart(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<ServiceStart>(_bytes, SERVICE_START_VERSION, LAUNCHER_RECORD_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteLauncherCall(const LauncherCall& _call) noexcept
{
  return WriteRecord(_call, LAUNCHER_CALL_VERSION, LAUNCHER_RECORD_BYTES_MAX);
}

std::expected<LauncherCall, EncodingFault> ReadLauncherCall(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<LauncherCall>(_bytes, LAUNCHER_CALL_VERSION, LAUNCHER_RECORD_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteLauncherAnswer(LauncherAnswer _answer) noexcept
{
  return WriteRecord(AnswerNumber{_answer}, LAUNCHER_ANSWER_VERSION, LAUNCHER_RECORD_BYTES_MAX);
}

std::expected<LauncherAnswer, EncodingFault> ReadLauncherAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<AnswerNumber>(_bytes, LAUNCHER_ANSWER_VERSION, LAUNCHER_RECORD_BYTES_MAX)
    .transform([](const AnswerNumber& _number) { return _number.answer; });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteServiceCall(const ServiceCall& _call) noexcept
{
  return WriteRecord(_call, SERVICE_CALL_VERSION, LAUNCHER_RECORD_BYTES_MAX);
}

std::expected<ServiceCall, EncodingFault> ReadServiceCall(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<ServiceCall>(_bytes, SERVICE_CALL_VERSION, LAUNCHER_RECORD_BYTES_MAX);
}

} // namespace Neuron::Encoding
