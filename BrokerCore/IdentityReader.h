// BrokerCore/IdentityReader.h
//
// What the broker does before anything else: it reads its keys, the key-event log, the credentials and the signing chains
// from the object store, and checks them like anything that came from outside (ADR-050). Nothing is served and nothing
// is signed until all of it holds.
#pragma once

#include "BrokerCore/LocalIdentity.h"
#include "BrokerCore/Neighbor.h"
#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Credentials.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/ServiceParts.h"
#include "Platform/Port.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace Neuron::BrokerCore
{

class IdentityReader
{
public:
  /// The identity, or none with the reason, which is for the person.
  using OnRead = std::function<void(std::unique_ptr<LocalIdentity>&&, std::string_view)>;

  /// The port and the store outlive the reader.
  IdentityReader(Platform::Port& _port, Neighbor& _store, OnRead&& _onRead) noexcept;

  IdentityReader(const IdentityReader&) = delete;
  IdentityReader& operator=(const IdentityReader&) = delete;

  /// Everything follows from here, and ends in one call of what the reader was given.
  void Start() noexcept;

private:
  void ReadKeys() noexcept;
  void ReadFloor() noexcept;
  void ReadEvents(std::uint64_t _start) noexcept;
  void ReadCredentials(std::uint64_t _start) noexcept;
  void SettleLog() noexcept;
  void ReadChains() noexcept;
  void ReadChain(std::uint64_t _after) noexcept;
  void FinishChain() noexcept;

  void Fail(std::string_view _reason) noexcept;

  /// Asks the store, and goes on with the result of the kind that was asked for. Anything else ends the reading.
  template <class Result, class Request, class Fn> void Ask(const Request& _request, Fn&& _goOn) noexcept;

  Platform::Port& m_port;
  Neighbor& m_store;
  OnRead m_onRead;
  std::optional<Encoding::DeviceKeys> m_keys;
  std::unique_ptr<LocalIdentity> m_identity;
  std::uint64_t m_eventCount = 0;
  std::vector<Encoding::SignedRecord> m_waitingEvents; // that cite something not read yet
  Encoding::Credentials m_waitingCredentials;
  std::vector<Crypto::Hash256> m_chainsToRead;
  Encoding::ChainStretch m_stretch;
  std::vector<std::vector<std::uint8_t>> m_chainSignatures;
};

} // namespace Neuron::BrokerCore
