// Encoding/AddressText.h
//
// An address as a person types it: at the start of an installation, and on the screen to name a machine.
#pragma once

#include "Encoding/PeerAddress.h"

#include <optional>
#include <string_view>

namespace Neuron::Encoding
{

/// An address and a UDP port number as people write them: `192.0.2.1:4100`, or `[2001:db8::1]:4100` (RFC 4291, section
/// 2.2, form 1 and 2). Decimal numbers have no leading zeros, and port number zero is refused.
[[nodiscard]] std::optional<PeerAddress> ReadAddressText(std::string_view _text) noexcept;

} // namespace Neuron::Encoding
