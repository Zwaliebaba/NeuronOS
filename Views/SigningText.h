// Views/SigningText.h
//
// What a question of NeuronCore's says (ADR-107). Where something is to be signed, every word comes from the bytes that
// get signed, and not from whoever asked for it: a record that this build can't say in full is not asked about.
//
// A name stands beside the thing's own number and what it is, never in their place: names can be changed on any device.
// It is written whole, so that no two different names look the same (Views/NameWords.h), and where another thing of the
// same kind has a name that looks like it, the question says so (ADR-133).
#pragma once

#include "Encoding/BackupDesk.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/TaskRequests.h"
#include "Views/ShownWorkspace.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Neuron::Views
{

struct QuestionLine
{
  std::string label;
  std::string text;
  bool isWarning = false;

  bool operator==(const QuestionLine&) const = default;
};

struct QuestionText
{
  std::string title;
  std::vector<QuestionLine> lines;
  std::string approveLabel;
  bool isSigned = false; // it takes a root key, and not a press alone

  bool operator==(const QuestionText&) const = default;
};

/// A key event that a root key is to sign. Nothing when the bytes are none, or of a kind that is not asked for here.
/// `_resting` is what rests on the root key that the event replaces: without it, that is not asked about.
[[nodiscard]] std::optional<QuestionText> TextOfKeyEvent(std::span<const std::uint8_t> _event, const Crypto::Hash256& _rootKey,
                                                         const ShownWorkspace& _workspace,
                                                         const Encoding::WhatRestsOn* _resting = nullptr) noexcept;
/// Opening the recovery key with that root key, and locking it for one. Neither signs anything, and both take the key.
[[nodiscard]] QuestionText TextOfOpeningRecoveryKey(const Crypto::Hash256& _rootKey) noexcept;
[[nodiscard]] QuestionText TextOfLockingRecoveryKey(const Crypto::Hash256& _rootKey, const ShownWorkspace& _workspace) noexcept;
/// The event that makes this machine a device of an identity whose devices are all lost. The identity is the one the root
/// key let this machine read, since the event names only what it rests on.
[[nodiscard]] std::optional<QuestionText> TextOfAddingThisMachine(std::span<const std::uint8_t> _event, const Crypto::Hash256& _identity,
                                                                  const Crypto::Hash256& _rootKey) noexcept;

/// The switch to new root keys, as the fallback key and a root key are to sign it (ADR-078). The keys are from the bytes
/// that get signed. What it does to your devices is the word of this device's broker, which worked it out, and the
/// question says so. Nothing when the bytes are no switch.
[[nodiscard]] std::optional<QuestionText> TextOfSwitch(const Encoding::SwitchPrepared& _prepared, const Crypto::Hash256& _rootKey,
                                                       const ShownWorkspace& _workspace) noexcept;

/// An approval that a root key is to sign.
[[nodiscard]] std::optional<QuestionText> TextOfApproval(std::span<const std::uint8_t> _approval,
                                                         const ShownWorkspace& _workspace) noexcept;

/// The permissions that a root key is to sign so that this machine may read the storage nodes (ADR-082). Nothing where one
/// can't be read, or where they are not all for one machine and one identity.
[[nodiscard]] std::optional<QuestionText> TextOfPermits(std::span<const std::vector<std::uint8_t>> _permits) noexcept;

/// Publishing what a package holds (ADR-142): every word is from the bytes that would be published, or from what this
/// device knows. Nothing where it asks for something that this build has no words for.
[[nodiscard]] std::optional<QuestionText> TextOfPackage(const PackageFacts& _facts, const ShownWorkspace& _workspace) noexcept;

/// What takes a press and no root key, because it only takes something away.
[[nodiscard]] QuestionText TextOfSuspension(const Encoding::AskSuspend& _request, const ShownWorkspace& _workspace) noexcept;
[[nodiscard]] QuestionText TextOfStop(const Encoding::StopHosting& _request, const ShownWorkspace& _workspace) noexcept;
[[nodiscard]] QuestionText TextOfContinuing(const Encoding::RecoveryState& _restore) noexcept;
[[nodiscard]] QuestionText TextOfForgetting(const Encoding::AskForgetNode& _request, const ShownWorkspace& _workspace) noexcept;
[[nodiscard]] QuestionText TextOfStopServing(const Encoding::AskStopServing& _request, const ShownMachine& _machine) noexcept;
[[nodiscard]] QuestionText TextOfMarking(const Encoding::MarkSensitive& _request, const ShownWorkspace& _workspace) noexcept;

} // namespace Neuron::Views
