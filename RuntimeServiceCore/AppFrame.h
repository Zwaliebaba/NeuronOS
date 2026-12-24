// RuntimeServiceCore/AppFrame.h
//
// The app whose view is open in the workspace, seen from the workspace: which one it is, how large its frame is, what it
// shows, and which of the person's input is its own (ADR-107). The core runs the app, and this says what the core is to do.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "RuntimeServiceCore/RuntimeCore.h"
#include "Views/QuestionView.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// R8: a public aggregate, so plain fields.
struct OpenViewCommand
{
  Crypto::Hash256 app{};
  Crypto::Hash256 task{}; // it runs as sensitive as this, and calls objects of no other
  std::int32_t widthSteps = 0;
  std::int32_t heightSteps = 0;
};
struct CloseViewCommand
{
};
using ViewCommand = std::variant<OpenViewCommand, CloseViewCommand, ViewEvent>;

class AppFrame
{
public:
  /// What the workspace has open now, and its frame. `_picture` is the number of the picture that is being made.
  /// The same app in another task is another run of it.
  void Follow(const std::optional<Crypto::Hash256>& _app, const Crypto::Hash256& _task, const Views::Room& _frame,
              std::uint64_t _picture) noexcept;

  /// True when it has to be drawn again.
  [[nodiscard]] bool OnShown(ViewShown _shown) noexcept;
  /// True when it was the one that is open.
  [[nodiscard]] bool OnEnded(const ViewEnded& _ended) noexcept;
  /// The screen left the app's list out, because it breaks a rule.
  void OnLeftOut() noexcept;

  /// Takes what is the app's own. False for what is the workspace's, or both's.
  [[nodiscard]] bool Take(const Encoding::TakeInput& _taken) noexcept;
  /// Something came in front of it: what was begun there is given up.
  void LosePresses() noexcept;

  /// What the screen is to put in the frame, or nothing while the app has shown nothing.
  [[nodiscard]] std::optional<Encoding::AppPicture> Picture(std::uint32_t _frameItem, std::string_view _name) const noexcept;

  [[nodiscard]] std::vector<ViewCommand> TakeCommands() noexcept;

private:
  void Tell(ViewEvent _event) noexcept;
  void SetFocus(bool _isFocused) noexcept;

  std::optional<Crypto::Hash256> m_app;
  Crypto::Hash256 m_task{};
  Views::Room m_frame;
  std::vector<std::uint8_t> m_list;
  std::uint64_t m_since = 0; // the first picture that has it: what was pressed before is not its own
  bool m_isFocused = false;  // the person's keys are for the app
  bool m_isPressed = false;
  std::vector<ViewCommand> m_commands;
};

} // namespace Neuron::RuntimeServiceCore
