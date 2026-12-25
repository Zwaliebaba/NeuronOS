// Tools/SimulatedPlatform/SimulatedSecurityKey.h
//
// A question to a security key as one simulated process asked it (ADR-146). The test is the person and the key: it reads
// what was asked, and says what came of it. What is simulated is when the process hears of that.
#pragma once

#include "Platform/Identifiers.h"
#include "Platform/SecurityKey.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Neuron::SimulatedPlatform
{

/// R8: a public aggregate, so plain fields, as in Platform::SecurityKeyQuestion.
struct AskedSecurityKey
{
  Platform::SecurityKeyTask task = Platform::SecurityKeyTask::Sign;
  std::string name;
  std::string title;
  std::vector<std::uint8_t> clientData;
  std::vector<std::vector<std::uint8_t>> credentials;
  std::vector<std::uint8_t> number;
  bool isPinRequired = true;
  bool isDiscoverable = false;
  bool isGivenUp = false; // the process asked to end it
};

/// R8: a public aggregate, so plain fields, as in Platform::SecurityKeyAnswered.
struct SecurityKeyReply
{
  Platform::SecurityKeyOutcome outcome = Platform::SecurityKeyOutcome::Answered;
  std::vector<std::uint8_t> credential{};
  std::vector<std::uint8_t> authenticatorData{};
  std::vector<std::uint8_t> signature{};
  std::vector<std::uint8_t> secret{};
};

} // namespace Neuron::SimulatedPlatform
