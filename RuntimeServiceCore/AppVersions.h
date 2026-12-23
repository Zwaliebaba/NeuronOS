// RuntimeServiceCore/AppVersions.h
//
// Which of an app's versions may run, and what the next one has to follow (ADR-096). Both go by what follows what among
// the versions you published. A version that counts for nothing can be made by whoever hosts the app, in any number, so
// it may change neither.
#pragma once

#include "Crypto/Hash256.h"

#include <cstddef>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// R8: a public aggregate, so plain fields.
struct AppVersion
{
  Crypto::Hash256 change{};         // the change that made it, by name
  std::vector<std::size_t> follows; // earlier ones among the versions given; the app's creation is not among them
  bool isAdmitted = false;
};

/// The versions that stand in one line with every other admitted one, the newest last. Each version comes after those it
/// follows. Two that were published apart are in no line.
[[nodiscard]] std::vector<std::size_t> VersionsInLine(std::span<const AppVersion> _versions) noexcept;

/// What the next version of the app follows, by name and in ascending order: every admitted version that no other
/// admitted one follows, or the app's creation where there is none. Whoever publishes takes these and never the heads
/// the store has. A device that forges changes can make so many heads that the version before would not be among those a
/// change may name, and then the old version and the new one would stand in no line. It gives all of them, also more
/// than one change may follow (Encoding/Change.h), which takes that many versions of yours published apart.
[[nodiscard]] std::vector<Crypto::Hash256> WhatToFollow(const Crypto::Hash256& _app, std::span<const AppVersion> _versions) noexcept;

} // namespace Neuron::RuntimeServiceCore
