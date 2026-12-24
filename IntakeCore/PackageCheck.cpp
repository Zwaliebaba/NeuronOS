// IntakeCore/PackageCheck.cpp
#include "pch.h"
#include "IntakeCore/PackageCheck.h"

#include "AppPackage/PackageFile.h"
#include "PCode/ComponentFile.h"
#include "PCode/ComponentShape.h"
#include "Runtime/ComponentShape.h"

#include <algorithm>
#include <cstddef>
#include <optional>

namespace Neuron::IntakeCore
{

AppPackage::DoorWord CheckPackage(std::span<const std::uint8_t> _bytes) noexcept
{
  const auto package = AppPackage::ReadPackage(_bytes);
  if (!package)
  {
    return AppPackage::WordOf(package.error());
  }
  const auto hasBuildToRun = [](const Encoding::AppComponent& _component)
  { return std::ranges::contains(_component.builds, PCode::PCODE_VERSION, &Encoding::ComponentBuild::pcodeVersion); };
  if (!std::ranges::all_of(package->checked.manifest.components, hasBuildToRun))
  {
    return AppPackage::DoorWord::ForLaterVersion;
  }
  for (std::size_t index = 0; index < package->builds.size(); ++index)
  {
    const AppPackage::BuildPlace& place = package->checked.builds[index];
    if (place.build.pcodeVersion != PCode::PCODE_VERSION)
    {
      continue;
    }
    // One at a time, and gone before the next: the reader's tables are larger than the file they are of.
    const std::optional<PCode::ComponentShape> shape = Runtime::ReadComponentShape(package->builds[index]);
    const PCode::ComponentShape said{.interfaces = package->checked.manifest.components[place.componentIndex].interfaces,
                                     .memoryBytes = place.build.memoryBytes,
                                     .frameSlotCount = place.build.frameSlotCount};
    if (!shape || *shape != said)
    {
      return AppPackage::DoorWord::WrongComponent;
    }
  }
  return AppPackage::DoorWord::Whole;
}

} // namespace Neuron::IntakeCore
