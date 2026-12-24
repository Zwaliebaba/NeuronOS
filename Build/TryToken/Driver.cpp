// Temporary, never merged: starts the probe that asks, as SecurityKeyTests does.
#include "Platform/OpenPort.h"
#include "Platform/Port.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
using namespace Neuron;
static std::span<const std::uint8_t> B(std::string_view t) { return {reinterpret_cast<const std::uint8_t*>(t.data()), t.size()}; }
int main()
{
  for (int round = 0; round < 3; ++round)
  {
    const auto folder = std::filesystem::temp_directory_path() / L"NeuronCoreTry";
    std::filesystem::create_directories(folder);
    const std::u8string path = folder.u8string();
    auto port = std::move(*Platform::OpenPort());
    std::ignore = port->OpenInstallation({reinterpret_cast<const std::uint8_t*>(path.data()), path.size()});
    std::optional<Platform::ProcessId> shown;
    for (const char* does : {"display", "ask"})
    {
      const bool asks = std::string_view(does) == "ask";
      const auto pair = *port->CreateChannelPair();
      fprintf(stderr, "== %s\n", does);
      const auto process = port->StartProcess({.program = "PortProbe", .channels = {&pair.second, 1}, .startupBytes = B(does), .grants = {.display = !asks, .securityKeys = asks}, .askingAt = asks ? shown : std::nullopt});
      fprintf(stderr, "   %s\n", process ? "started" : ("fault " + std::to_string(int(process.error()))).c_str());
      if (!process) continue;
      if (!asks) shown = *process;
      for (;;)
      {
        const auto event = port->Wait(port->MonotonicNanoseconds() + 10'000'000'000ull);
        if (const auto* m = std::get_if<Platform::MessageArrived>(&event))
        {
          const std::string text(m->bytes.begin(), m->bytes.end());
          fprintf(stderr, "   %s\n", text.c_str());
          if (text == "done") break;
          continue;
        }
        if (const auto* e = std::get_if<Platform::ProcessEnded>(&event)) { fprintf(stderr, "   ended %x\n", e->exitStatus); break; }
        fprintf(stderr, "   event %zu\n", event.index());
        break;
      }
    }
  }
}
