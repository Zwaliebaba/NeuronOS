// Rules/KeyEventLists.h
//
// What a device writes into a key event it is about to sign with a root key: what the event rests on and what else
// its signer has seen (ADR-033). Whoever makes key events uses this one function, so that no two makers come to
// differ, and the harness judges the events it makes.
#pragma once

#include "Crypto/Hash256.h"
#include "Rules/KeyEvent.h"
#include "Rules/KeyEventLog.h"

#include <span>
#include <vector>

namespace Neuron::Rules
{

struct KeyEventLists
{
  std::vector<Crypto::Hash256> restsOn;
  std::vector<Crypto::Hash256> hadSeen;
  std::vector<Crypto::Hash256> keeps;
  std::vector<SuspensionReach> reaches;
};

/// The lists for `_event`, which has every field but its lists, by a signer that holds `_view`.
///
/// It rests on the event that made its signing key a root key as `_view` judges it, on the additions of the devices it
/// names, and on what else its kind needs (Rules/KeyEvent.h). If the key is no root key in `_view`, it rests on every
/// event that once made it one, and will not count. It names every other judged event of `_view` as seen, so that it
/// voids nothing its signer knew of. A lift or an acceptance reaches every suspension of its subject in `_view`. A
/// removal keeps the suspensions in `_keeps` that the removed device signed, and by default none.
///
/// A suspension and the inception have no lists, and get none.
[[nodiscard]] KeyEventLists ListsFor(const JudgedLog& _view, const KeyEvent& _event, std::span<const Crypto::Hash256> _keeps = {}) noexcept;

} // namespace Neuron::Rules
