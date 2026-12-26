// RuntimeServiceCore/AppShelf.h
//
// The apps that this device has and their versions, for the screen (ADR-142): what each calls itself, whose it is, and
// which versions were published apart. They are read again when one of them changes, and only while somebody can see it.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/AppManifest.h"
#include "PCode/ComponentShape.h"
#include "RuntimeServiceCore/AppSurvey.h"
#include "RuntimeServiceCore/CallBook.h"
#include "RuntimeServiceCore/ContentSeal.h"
#include "Views/ShownPackage.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// R8: a public aggregate, so plain fields.
struct RunningVersion
{
  Crypto::Hash256 change{}; // that published it
  Encoding::AppManifest manifest;

  bool operator==(const RunningVersion&) const = default;
};

/// The version of the app that counts. Where two were published apart, that is the last they both follow. **None where it is
/// not known to be by the maker of the app**: any device of yours can publish one, also one that was taken over, and nobody
/// was asked whether its code may run here.
[[nodiscard]] std::optional<RunningVersion> RunningVersionOf(const SurveyedApp& _app) noexcept;

class AppShelf
{
public:
  /// `_calls` outlives it.
  AppShelf(CallBook& _calls, std::function<void()> _onChanged) noexcept;
  AppShelf(const AppShelf&) = delete;
  AppShelf& operator=(const AppShelf&) = delete;

  [[nodiscard]] const std::vector<Views::ShownApp>& Shown() const noexcept;
  /// See `RunningVersionOf`. None too for an app that was not read yet.
  [[nodiscard]] const RunningVersion* RunningOf(const Crypto::Hash256& _app) const noexcept;

  /// Reads them, from now on whenever there is a reason to.
  void Begin() noexcept;
  /// Nobody looks any more.
  void Rest() noexcept;

  /// These apps are in some task. One that was not there before is read.
  void OnApps(const std::set<Crypto::Hash256>& _apps) noexcept;
  void OnWritten(const Crypto::Hash256& _object) noexcept;

  void OnTime() noexcept;
  /// Zero for none.
  [[nodiscard]] std::uint64_t NextNanoseconds() const noexcept;

private:
  void Look() noexcept;
  void Take(const SurveyedApps& _found) noexcept;

  CallBook& m_calls;
  std::function<void()> m_onChanged;
  std::vector<PCode::InterfaceShape> m_known;
  EpochKeys m_keys;
  AppSurvey m_survey;
  std::set<Crypto::Hash256> m_apps;
  std::vector<Views::ShownApp> m_shown;
  std::map<Crypto::Hash256, RunningVersion> m_running;
  bool m_isOn = false;
  bool m_isLooking = false;
  bool m_isStale = false;            // something changed while they were read
  std::uint64_t m_atNanoseconds = 0; // when to look again without a reason to
};

} // namespace Neuron::RuntimeServiceCore
