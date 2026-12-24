// RuntimeServiceCore/AppSurvey.h
//
// The apps that this device has, read anew each time: which versions of each count, what the next one has to follow,
// and by whom it is (ADR-096, ADR-142). It is run when a package has arrived and once more after the yes, so that
// nothing rests on what was so when the question was asked.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/AppManifest.h"
#include "Encoding/Manifest.h"
#include "RuntimeServiceCore/AppHistory.h"
#include "RuntimeServiceCore/CallBook.h"
#include "RuntimeServiceCore/ContentSeal.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// Of which app a version is, as far as its maker says so and proves it: a mark can be copied, and a signature can't.
/// R8: a public aggregate, so plain fields.
struct AppOrigin
{
  Crypto::Hash256 mark{};
  std::optional<Crypto::Hash256> publisher; // the name of its keys, none where nobody signed

  bool operator==(const AppOrigin&) const = default;
};

[[nodiscard]] AppOrigin OriginOf(const Encoding::AppManifest& _manifest) noexcept;

/// R8: a public aggregate, so plain fields.
struct SurveyedVersion
{
  Crypto::Hash256 change{};
  Crypto::Hash256 number{}; // of its manifest
  Encoding::AppManifest manifest;
  std::vector<Encoding::ManifestChunk> chunks;
  bool isFollowed = false; // the next version follows it
};

/// R8: a public aggregate, so plain fields.
struct SurveyedApp
{
  Crypto::Hash256 app{};
  std::vector<Crypto::Hash256> follows; // what the next version follows, as WhatToFollow has it
  /// The versions of those, and of the ones that all others stand in line with, the first and the last two. In order.
  std::vector<SurveyedVersion> versions;
  /// By the first version that every other one follows. Where there is none, by all that are to be followed, and
  /// nothing where those are not of one origin.
  std::optional<AppOrigin> origin;
};

/// R8: a public aggregate, so plain fields.
struct SurveyedApps
{
  std::vector<SurveyedApp> apps; // that have a version that counts, in ascending order
  std::size_t unreadCount = 0;   // those of which something can't be read here now
};

class AppSurvey
{
public:
  /// Nothing where the store did not answer.
  using OnDone = std::function<void(std::optional<SurveyedApps>&&)>;

  /// Both outlive it.
  AppSurvey(CallBook& _calls, EpochKeys& _keys) noexcept;

  /// Reads all of them. One that is running is dropped without a word.
  void Run(OnDone _onDone) noexcept;
  void Drop() noexcept;

private:
  void ListAfter(const std::optional<Crypto::Hash256>& _after) noexcept;
  void NextApp() noexcept;
  void GoOn() noexcept;
  void Take(std::span<const std::uint8_t> _record) noexcept;
  void Choose() noexcept;
  void EndApp(bool _isRead) noexcept;

  struct Reading
  {
    AppHistory history;
    AppChunkReader chunks;
    std::vector<std::size_t> wanted; // the versions to read, in order
    std::size_t firstInLine = 0;     // the index of that version, where there is one
    bool hasLine = false;
    SurveyedApp app;
  };

  CallBook& m_calls;
  EpochKeys& m_keys;
  std::uint64_t m_run = 0; // so that an answer to an earlier run is nobody's
  OnDone m_onDone;
  std::deque<Crypto::Hash256> m_toRead;
  std::unique_ptr<Reading> m_reading;
  SurveyedApps m_found;
};

} // namespace Neuron::RuntimeServiceCore
