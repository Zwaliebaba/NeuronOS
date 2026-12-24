// Tests/LauncherCoreTests/LauncherOptionsTests.cpp
#include "pch.h"
#include "LauncherCore/LauncherOptions.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::LauncherCoreTests
{
namespace
{

using Bytes = std::array<std::uint8_t, Encoding::NETWORK_ADDRESS_BYTES>;

void RequireAddress(std::string_view _text, const Bytes& _ipv6, std::uint16_t _portNumber)
{
  const Encoding::NetworkAddress expected{.ipv6 = _ipv6, .portNumber = _portNumber};
  Assert::IsTrue(LauncherCore::ReadNetworkAddress(_text) == expected, L"an address was refused, or read as another");
}

} // namespace

TEST_CLASS(LauncherOptionsTests)
{
public:
  TEST_METHOD(AnAddressIsReadAsPeopleWriteIt)
  {
    RequireAddress("192.0.2.1:4100", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 192, 0, 2, 1}, 4100);
    RequireAddress("0.0.0.0:1", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0, 0, 0, 0}, 1);
    RequireAddress("255.255.255.255:65535", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 255, 255, 255, 255}, 65535);
    RequireAddress("[::]:4100", {}, 4100);
    RequireAddress("[::1]:4100", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, 4100);
    RequireAddress("[2001:DB8::a:b]:4100", {0x20, 0x01, 0x0D, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x0A, 0, 0x0B}, 4100);
    RequireAddress("[fe80::]:4100", {0xFE, 0x80}, 4100);
    RequireAddress("[1:2:3:4:5:6:7:89ab]:4100", {0, 1, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7, 0x89, 0xAB}, 4100);
    RequireAddress("[1::3:4:5:6:7:8]:4100", {0, 1, 0, 0, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7, 0, 8}, 4100);
  }

  TEST_METHOD(WhatIsNoAddressIsRefused)
  {
    for (const std::string_view text : {"",
                                        ":",
                                        "192.0.2.1",
                                        "192.0.2.1:",
                                        "192.0.2.1:0",
                                        "192.0.2.1:65536",
                                        "192.0.2.1:04100",
                                        "192.0.2.1:+1",
                                        "192.0.2.1: 1",
                                        "192.0.2:4100",
                                        "192.0.2.1.5:4100",
                                        "192.0.2.:4100",
                                        "192.0.2.256:4100",
                                        "192.0.2.01:4100",
                                        "host:4100",
                                        "::1:4100",
                                        "[::1]",
                                        "[::1]4100",
                                        "[::1:4100",
                                        "[]:4100",
                                        "[:]:4100",
                                        "[:::]:4100",
                                        "[1::2::3]:4100",
                                        "[1:2:3:4:5:6:7]:4100",
                                        "[1:2:3:4:5:6:7:8:9]:4100",
                                        "[1:2:3:4:5:6:7::8]:4100",
                                        "[12345::]:4100",
                                        "[g::]:4100",
                                        "[:1::]:4100",
                                        "[::1:]:4100",
                                        "[1:2:3:4:5:6:7:]:4100",
                                        "[::ffff:192.0.2.1]:4100",
                                        "[fe80::1%1]:4100"})
    {
      Assert::IsFalse(LauncherCore::ReadNetworkAddress(text).has_value(), std::wstring(text.begin(), text.end()).c_str());
    }
  }

  TEST_METHOD(OptionsComeInAnyOrder)
  {
    const auto options =
      LauncherCore::ReadLauncherOptions(R"(  --peer [::1]:4200   --installation "C:\My files\home\" --address 127.0.0.1:4100 )");
    Assert::IsTrue(options.has_value());
    Assert::AreEqual(std::string(R"(C:\My files\home\)"), options->installation);
    Assert::IsTrue(options->ownAddress == LauncherCore::ReadNetworkAddress("127.0.0.1:4100"));
    Assert::IsTrue(options->peerAddress == LauncherCore::ReadNetworkAddress("[::1]:4200"));

    const auto alone = LauncherCore::ReadLauncherOptions("--installation home --address 127.0.0.1:4100");
    Assert::IsTrue(alone.has_value() && !alone->peerAddress);
    Assert::IsFalse(alone->hasScreen);
    const auto read = [](std::string_view _screen)
    { return LauncherCore::ReadLauncherOptions("--installation home --address 127.0.0.1:4100 " + std::string(_screen)); };
    Assert::IsTrue(read("--screen on").has_value() && read("--screen on")->hasScreen);
    Assert::IsTrue(read("--screen off").has_value() && !read("--screen off")->hasScreen);
    Assert::IsFalse(read("--screen yes").has_value());
    Assert::IsFalse(read("--screen on --screen on").has_value());
    Assert::AreEqual(std::string("home"), alone->installation);
  }

  TEST_METHOD(WhatIsMissingDoubledOrUnknownIsRefused)
  {
    for (const std::string_view line :
         {"", "   ", "--installation home", "--address 127.0.0.1:4100", "--installation home --address",
          "--installation home --address host", "--installation home --installation home --address 127.0.0.1:4100",
          "--installation home --address 127.0.0.1:4100 --address 127.0.0.1:4100", "--installation \"\" --address 127.0.0.1:4100",
          "--installation \"home --address 127.0.0.1:4100", "--installation \"home\"x --address 127.0.0.1:4100",
          "--installation home --address 127.0.0.1:4100 --help me", "home --address 127.0.0.1:4100", "\"\" x"})
    {
      Assert::IsFalse(LauncherCore::ReadLauncherOptions(line).has_value(), std::wstring(line.begin(), line.end()).c_str());
    }
  }
};

} // namespace Neuron::LauncherCoreTests
