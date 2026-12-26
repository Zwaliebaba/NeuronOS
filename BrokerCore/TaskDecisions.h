// BrokerCore/TaskDecisions.h
//
// What you decide about a task and this device records: approvals, which machines host its objects, and taking both back
// (Design/Workspace.md, "Tasks, not apps"; ADR-086, ADR-087). The deciding device's broker signs hosting decisions and
// renews its own while what they rest on lasts. Withdrawing needs no deciding device: any home or cache device does it.
//
// A request comes by way of the runtime, which may have been taken over, so nothing in it is believed because of who
// brought it. An approval bears a root key's signature or is refused. What takes away is done for whoever asks. What is
// left is hosting on a home device of yours, or an object of a task that is not sensitive: for those a click is enough
// (ADR-041), and the broker can't tell a click from the runtime's own wish.
//
// The same goes for an agent (ADR-090): what you delegate to it reaches no further than your devices do already, so it
// takes a click, and stopping it is for whoever asks, on any home or cache device.
//
// Asking again for something that gives changes nothing, and answers as the first time. Asking again to take away takes
// away again, also what was given in between.
#pragma once

#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/Approval.h"
#include "Encoding/Credentials.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/ServiceAnswer.h"
#include "Encoding/TaskRequests.h"

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{

/// How long one hosting decision may last. You choose it when you place an object (Design/ActiveObjects.md, "Hosting").
/// A decision is kept for good, and one that ends within hours would be renewed thousands of times a year.
inline constexpr std::uint64_t HOSTING_NANOSECONDS_MIN = NANOSECONDS_PER_SECOND * 3600 * 24;
inline constexpr std::uint64_t HOSTING_NANOSECONDS_MAX = HOSTING_APPROVAL_NANOSECONDS_MAX;

/// How far ahead of this device's clock a request to host may be dated. The runtime that asks is on the same machine.
inline constexpr std::uint64_t REQUEST_AHEAD_NANOSECONDS_MAX = NANOSECONDS_PER_SECOND * 60 * 10;

class TaskDecisions
{
public:
  using Answered = Encoding::ServiceAnswer<Encoding::TaskAnswer>;
  using OnAnswer = std::function<void(Answered&&)>;

  /// The parts outlive this.
  explicit TaskDecisions(ServingParts& _parts) noexcept;

  /// Answers a TaskRequest once, when what it did is durable. Past the deadline, on the port's own clock, it signs nothing
  /// that it had not begun to.
  void Serve(std::span<const std::uint8_t> _body, std::uint64_t _deadlineNanoseconds, OnAnswer&& _onAnswer) noexcept;

  /// Renews what is due, and tries again to keep a withdrawal that the store did not take.
  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

private:
  struct Asked
  {
    std::uint64_t deadlineNanoseconds = 0;
    OnAnswer onAnswer;
  };
  /// Either why not, as a detail, or what was made.
  template <class Made> using Judged = std::expected<Made, std::uint32_t>;
  /// Said of an attempt that lacks a creation, which is fetched before the next one.
  static constexpr std::uint32_t CREATION_MISSING = 0;

  struct Signed
  {
    Crypto::Hash256 name{};
    std::optional<Encoding::Credential> item; // none when it is held already
  };

  void Draft(const std::shared_ptr<Asked>& _asked, const Encoding::DraftApproval& _draft) noexcept;
  void Give(const std::shared_ptr<Asked>& _asked, Encoding::GiveApproval&& _given) noexcept;
  void Host(const std::shared_ptr<Asked>& _asked, const Encoding::HostObject& _hosted) noexcept;
  void Stop(const std::shared_ptr<Asked>& _asked, const Encoding::StopHosting& _stopped) noexcept;
  void Tell(const std::shared_ptr<Asked>& _asked, const Encoding::AskTasks& _tasks) noexcept;
  void TellWhatRestsOn(const std::shared_ptr<Asked>& _asked, const Encoding::AskWhatRestsOn& _key) noexcept;
  void Mark(const std::shared_ptr<Asked>& _asked, const Encoding::MarkSensitive& _marked) noexcept;
  void Delegate(const std::shared_ptr<Asked>& _asked, Encoding::DelegateToAgent&& _delegated) noexcept;
  void StopAgent(const std::shared_ptr<Asked>& _asked, const Encoding::StopAgent& _stopped) noexcept;
  void WriteTrail(const std::shared_ptr<Asked>& _asked) noexcept;

  /// Has a check made with the creations it needs, and then what it judged committed and taken into the book. The check
  /// is made again when the commit is built, because a removal or a withdrawal may have come in between.
  void Issue(const std::shared_ptr<Asked>& _asked, std::function<Judged<Signed>()>&& _judge,
             std::function<Encoding::TaskAnswer(const Crypto::Hash256&)>&& _answer) noexcept;

  [[nodiscard]] Judged<Encoding::Approval> JudgeDraft(const Encoding::DraftApproval& _draft) const noexcept;
  [[nodiscard]] Judged<Signed> JudgeGiven(const Encoding::GiveApproval& _given) const noexcept;
  [[nodiscard]] Judged<Signed> JudgeHosted(const Encoding::HostObject& _hosted) const noexcept;
  [[nodiscard]] Judged<Signed> JudgeDelegated(const Encoding::DelegateToAgent& _asked) const noexcept;
  /// Whether a scope may be given: devices of yours that can run an agent, and objects of the task.
  [[nodiscard]] Judged<std::monostate> JudgeScope(const Encoding::AgentScope& _scope, const Crypto::Hash256& _task) const noexcept;
  /// Whether an object is an agent of the task that nobody stopped.
  [[nodiscard]] Judged<std::monostate> JudgeAgent(const Crypto::Hash256& _agent, const Crypto::Hash256& _task) const noexcept;
  /// The agents that were delegated to for these tasks, as they stand now.
  [[nodiscard]] std::vector<Encoding::KnownAgent> KnownAgentsOf(std::span<const Crypto::Hash256> _tasks,
                                                                bool& _outIsMissing) const noexcept;
  /// Whether this device decides a task now.
  [[nodiscard]] Judged<std::monostate> JudgeTask(const Crypto::Hash256& _task) const noexcept;
  [[nodiscard]] Encoding::Credential Sign(const Encoding::HostingDecision& _decision) const noexcept;
  [[nodiscard]] Encoding::Credential Sign(const Encoding::AgentDelegation& _delegation) const noexcept;

  /// Every approval and every hosting decision, with those that are signed and on their way to the store.
  [[nodiscard]] std::map<Crypto::Hash256, Encoding::Approval> KnownApprovals() const noexcept;
  [[nodiscard]] std::map<Crypto::Hash256, Encoding::HostingDecision> KnownDecisions() const noexcept;
  /// Ends everything about a matter, also what this device has not heard of, and answers when that is durable.
  void Withdraw(const std::shared_ptr<Asked>& _asked, const Encoding::WithdrawnMatter& _matter,
                std::function<Encoding::TaskAnswer()>&& _answer) noexcept;
  /// Ends it at once in this device's own book. False when that has no room for one more matter.
  [[nodiscard]] bool End(const Encoding::WithdrawnMatter& _matter) noexcept;
  /// Answers once every withdrawal this device made is durable.
  void AnswerWhenKept(const std::shared_ptr<Asked>& _asked, Encoding::TaskAnswer&& _answer) noexcept;
  void KeepWithdrawals(std::function<void(const CommitEnd&)>&& _onKept) noexcept;

  void Renew() noexcept;
  /// The renewals that are due, no more than one commit holds. `_outIsMissing` is set when a creation was missing.
  [[nodiscard]] std::vector<Encoding::HostingDecision> FindDue(bool& _outIsMissing) const noexcept;
  /// The same for agents, as many as `_max`. A delegation that ran out while this device was away is renewed too: you
  /// said until when the agent works, and nobody stopped it.
  [[nodiscard]] std::vector<Encoding::AgentDelegation> FindDueAgents(std::size_t _max, bool& _outIsMissing) const noexcept;
  /// How long until the next decision of this device is due, and no longer than between two looks.
  [[nodiscard]] std::uint64_t NanosecondsToRenewal() const noexcept;

  ServingParts& m_parts;
  std::map<MatterKey, Encoding::Credential> m_unkept;        // withdrawals this device made and that are not durable yet
  std::map<Crypto::Hash256, Encoding::Credential> m_issuing; // asked for and signed, and not durable yet
  bool m_isRenewing = false;
  std::uint64_t m_viewLookedAt = 0;
  std::uint64_t m_nextLookNanoseconds = 0; // on the port's own clock
};

} // namespace Neuron::BrokerCore
