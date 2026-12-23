// BrokerCore/LocalIdentity.h
//
// Everything this device knows of your identity and of its own place in it, together (ADR-050).
#pragma once

#include "BrokerCore/Authority.h"
#include "BrokerCore/ChainBook.h"
#include "BrokerCore/CredentialBook.h"
#include "BrokerCore/Creations.h"
#include "BrokerCore/KeyLog.h"
#include "BrokerCore/Signer.h"
#include "BrokerCore/TrustedClock.h"
#include "BrokerCore/Unwrapper.h"
#include "Crypto/Hash256.h"
#include "Encoding/DeviceKeys.h"
#include "Platform/Port.h"

#include <memory>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

/// R8: a public aggregate, so plain fields. Its parts refer to each other, so it stays where it was made.
struct LocalIdentity
{
  LocalIdentity(const Platform::Port& _port, const Crypto::Hash256& _identity, const std::optional<Encoding::TimeFloor>& _floor) noexcept
    : log(_identity),
      credentials(log),
      chains(log),
      clock(_port, _floor),
      authority(log, credentials, creations, chains, clock, orders)
  {
  }

  LocalIdentity(const LocalIdentity&) = delete;
  LocalIdentity& operator=(const LocalIdentity&) = delete;

  /// This device.
  [[nodiscard]] const Crypto::Hash256& Self() const noexcept
  {
    return signer->Name().device;
  }

  /// The other devices this one speaks with: yours, and neither removed nor suspended.
  [[nodiscard]] std::vector<Crypto::Hash256> PeerDevices() const noexcept
  {
    std::vector<Crypto::Hash256> peers = log.Members();
    std::erase_if(peers, [this](const Crypto::Hash256& _device) { return _device == Self() || !log.IsAccepted(_device); });
    return peers;
  }

  KeyLog log;
  CredentialBook credentials;
  ChainBook chains;
  Creations creations;
  Orders orders;
  TrustedClock clock;
  Authority authority;
  bool hasFixtureKeys = false;          // its keys lie open in the store, which only fixture keys do (ADR-076)
  std::unique_ptr<Signer> signer;       // there once the identity has been read whole
  std::unique_ptr<Unwrapper> unwrapper; // and so is this
};

} // namespace Neuron::BrokerCore
