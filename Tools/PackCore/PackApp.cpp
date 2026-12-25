// Tools/PackCore/PackApp.cpp
#include "pch.h"
#include "Tools/PackCore/PackApp.h"

#include "Runtime/ComponentShape.h"
#include "RuntimeServiceCore/RuntimeCore.h"

#include <cstddef>
#include <optional>
#include <utility>

namespace Neuron::PackCore
{

std::expected<std::vector<std::uint8_t>, PackRefusal> PackApp(const RuntimeServiceCore::AppLabel& _label,
                                                              std::span<const std::vector<std::uint8_t>> _files) noexcept
{
  if (_files.empty())
  {
    return std::unexpected(PackRefusal{.fault = PackFault::NoComponent});
  }
  std::vector<RuntimeServiceCore::ComponentToPublish> components;
  components.reserve(_files.size());
  for (std::size_t index = 0; index < _files.size(); ++index)
  {
    auto shape = Runtime::ReadComponentShape(_files[index]);
    if (!shape)
    {
      return std::unexpected(PackRefusal{.fault = PackFault::ComponentRefused, .componentIndex = index});
    }
    components.push_back({.file = _files[index], .shape = std::move(*shape)});
  }
  const std::vector<PCode::InterfaceShape> known = RuntimeServiceCore::KnownInterfaces(RuntimeServiceCore::StandardInterfaces());
  std::vector<std::size_t> order;
  const Encoding::AppManifest manifest = RuntimeServiceCore::DescribeApp(_label, components, known, order);
  if (RuntimeServiceCore::CheckLinks(manifest, known) != RuntimeServiceCore::LinkFault::None)
  {
    return std::unexpected(PackRefusal{.fault = PackFault::WrongLinks});
  }
  std::vector<std::span<const std::uint8_t>> builds;
  builds.reserve(order.size());
  for (const std::size_t place : order)
  {
    builds.push_back(components[place].file);
  }
  auto package = AppPackage::WritePackage(manifest, std::nullopt, builds);
  if (!package)
  {
    return std::unexpected(PackRefusal{.fault = PackFault::NotWritten});
  }
  return std::move(*package);
}

} // namespace Neuron::PackCore
