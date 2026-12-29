// Tools/FixtureCore/HeldInstallation.h
//
// What a stopped installation holds, as the fixture tool needs it for the two-machine test (Design/Demonstrator.md):
// which device it is, which others it knows, and the demonstrator's objects. A machine that joined by a code drew its
// keys itself, so nothing about it can be worked out from the seed. It reads fixture installations alone, whose keys lie
// open in the store.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Change.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Token.h"
#include "Platform/Port.h"
#include "Tools/FixtureCore/FixtureFault.h"

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::FixtureCore
{

/// R8: a public aggregate, so plain fields.
struct HeldInstallation
{
  std::optional<Encoding::DeviceKeys> keys;                             // none at a machine that is no device
  std::vector<std::pair<Crypto::Hash256, Encoding::AddDevice>> devices; // in the order the store holds the events
  std::vector<std::pair<Crypto::Hash256, Encoding::RemoveDevice>> removals;
  std::map<Crypto::Hash256, Encoding::CreateObject> objects;
  std::vector<std::pair<Crypto::Hash256, Encoding::Token>> tokens;
};

/// Hands every record that the installation's object store holds to `_look`, in their order. The installation is opened on
/// the port already, and is stopped.
[[nodiscard]] std::expected<void, FixtureFault> ReadRecords(Platform::Port& _port,
                                                            const std::function<void(std::span<const std::uint8_t>)>& _look,
                                                            std::uint64_t _timeoutNanoseconds) noexcept;

/// The same installation, read as what it holds.
[[nodiscard]] std::expected<HeldInstallation, FixtureFault> ReadHeldInstallation(Platform::Port& _port,
                                                                                 std::uint64_t _timeoutNanoseconds) noexcept;

/// The device that was added last, is not the installation's own and was not removed, or null. With `_isHome`, the last
/// one that is a home device.
[[nodiscard]] const std::pair<Crypto::Hash256, Encoding::AddDevice>* NewestOther(const HeldInstallation& _held, bool _isHome) noexcept;

} // namespace Neuron::FixtureCore
