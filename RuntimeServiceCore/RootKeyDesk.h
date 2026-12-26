// RuntimeServiceCore/RootKeyDesk.h
//
// Has a root key made or something signed with one, one at a time, and says meanwhile what the person is to do
// (ADR-107). What a stopped or an earlier try still answers goes nowhere.
#pragma once

#include "Encoding/Keys.h"
#include "RuntimeServiceCore/RootKeys.h"
#include "Views/ShownKeyStep.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

class RootKeyDesk
{
public:
  struct Signing
  {
    Crypto::Hash256 rootKey{};
    SignedKind kind = SignedKind::KeyEvent;
    bool hasOther = false;   // another root key could sign the same, once it is asked for anew
    bool isAnyRight = false; // any root key may sign it, so none is named
  };
  /// What it needs of its host, which outlives it.
  struct Host
  {
    std::function<void()> onChanged;
    std::function<void(std::string, bool)> say; // and whether it is bad
  };

  /// `_keys` outlives the desk, or is null where nothing here can use a root key.
  RootKeyDesk(Host _host, RootKeys* _keys) noexcept;

  [[nodiscard]] bool IsStandIn() const noexcept;
  /// None where nothing here can use one.
  [[nodiscard]] std::vector<Crypto::Hash256> Keys() const noexcept;
  /// Whether a key can be asked now. Where it can't, that is said.
  [[nodiscard]] bool IsReady() noexcept;
  /// What the person is to do, while something waits for a key.
  [[nodiscard]] const std::optional<Views::ShownKeyStep>& Shown() const noexcept;

  /// Whether the last making ended because nobody could say that the new key is on another security key than yours.
  [[nodiscard]] bool IsUnsure() const noexcept;

  void Make(bool _isUnsureAllowed, std::function<void(const Encoding::KeyGroup&)> _onMade) noexcept;
  /// `_onNotPrepared` prepares the same anew and asks the person again: the bytes they said yes to can't be signed any more.
  void Sign(const Signing& _signing, std::span<const std::uint8_t> _record, std::function<void(const std::vector<std::uint8_t>&)> _onSigned,
            std::function<void()> _onNotPrepared = {}) noexcept;
  void GoOn() noexcept;
  void GiveUp() noexcept;

private:
  [[nodiscard]] std::uint64_t Begin(const Views::ShownKeyStep& _step) noexcept;
  /// Takes what the try with this number says. True when it is done.
  [[nodiscard]] bool Take(std::uint64_t _attempt, const RootKeyProgress& _progress, bool _hasResult) noexcept;

  Host m_host;
  RootKeys* m_keys;
  std::optional<Views::ShownKeyStep> m_shown;
  std::uint64_t m_try = 0;
  bool m_isUnsure = false;
  bool m_mayLeaveEntry = false;                                            // as was said last in this try
  std::shared_ptr<const bool> m_life = std::make_shared<const bool>(true); // what is answered later sees that this is gone
};

} // namespace Neuron::RuntimeServiceCore
