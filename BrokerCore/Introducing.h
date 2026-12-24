// BrokerCore/Introducing.h
//
// A storage node and a device are introduced to each other by an address and short numbers (ADR-131). It is the
// exchange of a pairing (BrokerCore/Pairing.h) with contents of its own: the device commits to its signing keys, the
// name of its identity, the use it asks for and its random bytes, and the code and the second number are of that
// commitment, the name of the node's keys and both sides' random bytes.
//
// The node takes the approving side. Its person opens an introduction and is shown a number of eight digits. The device
// is typed the node's address and that number, and shows a code of six digits. The node is typed the code, shows what
// asked, and is told how much room it gets. Only that puts the device on the node's list, and once the store has kept
// the list the node shows a second number. The device is typed it, and only that puts the node in the device's book.
//
// No root key signs anything here and no log is handed over. What the code shows is that the keys are those of the
// machine in front of the person. The right to read another machine's backup is never given this way.
#pragma once

#include "BrokerCore/Backup.h"
#include "BrokerCore/MachineSigner.h"
#include "BrokerCore/NodeHost.h"
#include "BrokerCore/Pairing.h"
#include "BrokerCore/PeerSessions.h"
#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/PeerMessages.h"
#include "Platform/Port.h"
#include "Session/PeerName.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

/// What a device commits to besides its random bytes: the name of its signing keys, the name of its identity and the
/// use it asks for. Three parts of a fixed length. Nothing where the keys do not encode.
[[nodiscard]] std::optional<std::vector<std::uint8_t>>
IntroductionCommittedOf(const Encoding::KeyGroup& _deviceKeys, const Crypto::Hash256& _identity, Encoding::NodeRole _use) noexcept;

/// The node's side: one introduction at a time, which the person at its screen opened. It lives in a machine without
/// an identity, which is a storage node or is to become one.
class NodeIntroduction
{
public:
  using OnAnswer = NodeHost::OnAnswer;
  /// An answer for the device, or none: then the connection the message came over is ended, and it is told nothing.
  using OnReceived = std::function<void(std::optional<Encoding::PeerAnswer>&&)>;

  /// All of them outlive this.
  NodeIntroduction(Platform::Port& _port, PeerSessions& _sessions, NodeHost& _node, const MachineSigner& _signer) noexcept;

  NodeIntroduction(const NodeIntroduction&) = delete;
  NodeIntroduction& operator=(const NodeIntroduction&) = delete;

  [[nodiscard]] static bool IsAskedHere(const Encoding::BackupRequest& _request) noexcept;
  /// What the person asks: to open an introduction, or the code with or without the room. The answer is given once.
  void Ask(const Encoding::BackupRequest& _request, OnAnswer&& _onAnswer) noexcept;
  /// A message of an introduction from the machine the session names. The answer is given once.
  void Receive(const Session::PeerName& _peer, Encoding::PeerRequest&& _request, OnReceived&& _onReceived) noexcept;

  /// Whether the person has an introduction open now.
  [[nodiscard]] bool IsOpen() const noexcept;
  /// Ends an introduction whose time is up.
  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

private:
  struct Open
  {
    std::uint32_t number = 0;
    std::uint64_t endsAtNanoseconds = 0;
    Session::PeerName device{};               // whom it is with, once there is an approver
    std::optional<ExchangeApprover> approver; // from the first commitment that came with the number
    std::optional<Encoding::IntroductionOpen> opening;
    bool isReaderKept = false; // this part asked the sessions to hold the stranger's place
    bool wasShown = false;     // a code matched in a request before, so what asked was shown
    bool isKeeping = false;    // the new list is on its way to the store
    bool isKept = false;       // and it is there: the second number may be shown
  };

  [[nodiscard]] std::optional<Encoding::PeerAnswer> Take(Open& _open, const Session::PeerName& _peer,
                                                         const Encoding::IntroductionCommit& _commit) noexcept;
  [[nodiscard]] std::optional<Encoding::PeerAnswer> Take(Open& _open, const Session::PeerName& _peer,
                                                         const Encoding::IntroductionOpen& _opening) noexcept;
  void OpenOne(OnAnswer&& _onAnswer) noexcept;
  void TypeCode(const Encoding::AskTypeIntroductionCode& _typed, OnAnswer&& _onAnswer) noexcept;
  /// What the screen shows of the device before anybody says how much room it gets. None where the log this node holds
  /// of that identity names the keys as a removed device's: then nothing is given.
  [[nodiscard]] std::optional<Encoding::IntroducedDevice> Describe(const Encoding::IntroductionOpen& _opening) const noexcept;
  void Close() noexcept;

  Platform::Port& m_port;
  PeerSessions& m_sessions;
  NodeHost& m_node;
  const MachineSigner& m_signer;
  std::optional<Open> m_open;
  std::uint64_t m_openCount = 0; // which introduction an answer of the store is for
};

/// The device's side: one asking at a time, which the person at its screen began.
class DeviceIntroduction
{
public:
  using OnAnswer = OwnerDoor::OnAnswer;

  /// Both outlive this.
  DeviceIntroduction(ServingParts& _parts, Backup& _backup) noexcept;

  DeviceIntroduction(const DeviceIntroduction&) = delete;
  DeviceIntroduction& operator=(const DeviceIntroduction&) = delete;

  [[nodiscard]] static bool IsAskedHere(const Encoding::BackupRequest& _request) noexcept;
  /// What the person asks: to ask a node, or the second number. The answer is given once.
  void Serve(const Encoding::BackupRequest& _request, OnAnswer&& _onAnswer) noexcept;

  /// Whether this device is asking a node now, and the second number was not typed right yet.
  [[nodiscard]] bool IsUnderWay() const noexcept;
  /// Sends what is due, and ends an asking whose time is up or that somebody else answered.
  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

private:
  struct Asking
  {
    Encoding::AskIntroduceNode asked;
    std::uint64_t endsAtNanoseconds = 0;
    Encoding::KeyGroup ownKeys;
    Crypto::Hash256 identity{};
    PairingNonce nonce{};
    ExchangeAsker exchange;
    std::optional<Encoding::KeyGroup> nodeKeys; // from the challenge, once their name was the session's
    bool isOpened = false;                      // the node has the opening
    bool isAsking = false;                      // a message is on its way
    bool isKeeping = false;                     // the book is on its way to the store
    /// The second number, once it was typed right. From then on the asking ends only when the book is kept: a backup that
    /// runs holds the book, and may run longer than the five minutes.
    std::optional<std::uint32_t> confirmed;
    std::uint64_t keepAtNanoseconds = 0; // when the book is tried again by itself
    std::uint64_t sendAtNanoseconds = 0;
    std::uint64_t waitNanoseconds = 0;
  };

  void Begin(const Encoding::AskIntroduceNode& _asked, OnAnswer&& _onAnswer) noexcept;
  void Confirm(const Encoding::AskConfirmNode& _confirm, OnAnswer&& _onAnswer) noexcept;
  /// Puts the node in the book. Without somebody to answer it is this device trying again by itself.
  void Keep(OnAnswer&& _onAnswer) noexcept;
  void Send() noexcept;
  void OnEnded(std::uint64_t _asking, Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _answer) noexcept;
  void TakeChallenge(Asking& _asking, const Encoding::IntroductionChallenge& _challenge) noexcept;
  [[nodiscard]] Encoding::NodeAsked State() const noexcept;
  /// Ends the asking. What it ended with is told to the next request that asks how it stands, once.
  void End(Encoding::NodeAskStage _stage, std::uint32_t _detail) noexcept;
  [[nodiscard]] std::optional<Crypto::Hash256> Identity() const noexcept;

  ServingParts& m_parts;
  Backup& m_backup;
  std::optional<Asking> m_asking;
  std::uint64_t m_askingCount = 0;
  struct Ended
  {
    Encoding::AskIntroduceNode asked;
    Encoding::NodeAsked how;
  };
  std::optional<Ended> m_ended;
  /// The right number of a node that was added while nobody asked. It is told once, to who types that number.
  std::optional<std::uint32_t> m_addedUnasked;
};

} // namespace Neuron::BrokerCore
