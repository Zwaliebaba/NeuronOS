// Views/ListMaker.h
//
// Puts a list for Drawing together for NeuronCore's own views (ADR-107): items with their numbers, and the few shapes the
// views are made of.
//
// A view doesn't know how wide a letter is, since the fonts are the screen's (Drawing/DrawList.h). Where a height hangs
// on it, it is guessed here from above. A guess that is too low would let one text run over another, so the screen
// checks a question for that itself and takes no answer to it (ScreenCore/ShownPicture.h).
#pragma once

#include "Crypto/Hash256.h"
#include "Drawing/Color.h"
#include "Drawing/DrawList.h"
#include "Drawing/Geometry.h"

#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::Views
{

/// What an item of a view is, and what a press on it is meant for.
enum class Control : std::uint8_t
{
  Panel = 1, // holds others: `number` tells one from another
  Card,      // of the thing `first`, inside the thing `second`
  Label,
  OpenTask,
  OpenNames,
  OpenDevices,
  NewTaskField,
  CreateTask,
  GoalField, // of the task `first`
  KeepGoal,  // the goal at `number` of those the task `first` has
  FinishTask,
  ReopenTask,
  MarkSensitive,
  MarkNotSensitive,
  NameField, // for the thing `first`
  StartNaming,
  SaveName,
  ClearName,  // the name at `number`
  KeepTarget, // of the name at `number`, the target `first`
  Host,       // the object `first` on the device `second`
  StopHosting,
  Suspend,
  Lift,
  LiftAndAccept,
  Remove,
  OpenApp, // the app `first` in the task `second`
  CloseApp,
  PickForView, // the object `first` for the view of the app `second`
  MakeForView, // an object with the interface `first` for the app `second`
  AppFrame,
  Prefer,          // for the object `first`, the machine `second`
  PreferNone,      // for the object `first`
  OpenDescription, // of the machine `first`, for this and the next six
  RegionField,
  SaveRegion,
  KeepRegion, // the text at `number`
  CostField,
  SaveCost,
  KeepCost, // the text at `number`
  SetEnergy,
  SetWeight, // `number` is what it is of, and in the lower half how much
  UsualWeights,
  OpenBackup,
  BackUpNow,
  ForgetNode, // the storage node `first`
  AddNode,    // the page for it
  UseForBackup,
  UseForCheckpoint,
  NodeAddressField,
  NodeNumberField,
  AskNode,
  NodeConfirmationField,
  ConfirmNode,
  StopAdding,
  OpenNumbers, // what to write down, at a device
  ShowNumbers, // the same, after they were being typed back
  CheckNumbers,
  PaperIdentityField,
  PaperAddressField, // of the storage node `first`, and the next too
  PaperNodeField,
  ComparePaper,
  OpenServing, // at a machine that is no device: let a device introduce itself
  DeviceCodeField,
  TypeDeviceCode,
  RoomField,
  GiveRoom,
  EndServing,
  StopServing, // the machine `first`
  OpenJoining, // at such a machine: become one of your devices
  JoinAddressField,
  JoinNumberField,
  AskToJoin,
  SecondNumberField,
  BringSecondNumber,
  StopJoining,
  MakeNewKeys,
  OpenComingBack, // at such a machine: come back from a backup
  ComeIdentityField,
  ComeBackupAddressField,
  ComeBackupNumberField,
  ComeCheckpointAddressField,
  ComeCheckpointNumberField,
  ComeBack,
  LetRead,
  BecomeDevice,
  StopComingBack,
  OpenPairing, // at a device: add a machine to your devices
  JoinCodeField,
  TypeJoinCode,
  UseForAll,
  UseForPart,
  UseAsNode,
  UseAsRentedNode,
  AddDevice,
  EndPairing,
  OpenRestore, // what came back from the backup
  ContinueFromBackup,
  OpenRecoveryKeyPage,
  OpenRecoveryKey, // with the root key `first`
  LockRecoveryKey, // for the root key `first`
  CloseRecoveryKey,
  OpenRootKey, // the page that replaces the root key `first`, for this and the next three
  MakeRootKey,
  MakeRootKeyAnyway, // though it may be on the security key of another one
  ReplaceRootKey,
  ApproveTaskFirst, // the task `first` stays not sensitive, by another root key than the one that is to be replaced
  ApproveRunFirst,  // the object `first` goes on at the node `second`, the same way
  GoOnWithKey,      // the other security key is in
  GiveUpKey,
  UseOtherKey, // the root key that is asked is not at hand
  OpenSwitch,  // the page of the switch to new root keys, for this and the next eleven
  StopSwitch,
  SwitchKeyNotYours,   // the root key `first` was not yours where `number` is 1, and was after all where it is 0
  SwitchEventNotYours, // the same of the event `first`
  SwitchRestNotYours,  // the same of everything the root key `first` signed of which nothing was said
  SwitchEventsNext,    // the next events of the list, and the ones before
  SwitchEventsPrevious,
  SwitchKeep,      // the root key `first` is one of yours afterwards where `number` is 1
  SwitchNewKey,    // where `number` is 1, though it may be on the security key of another one
  SwitchBringBack, // the device `first` comes back all the same where `number` is 1
  PrepareSwitch,
  SignSwitch,
  BringInApp, // in the task `first`
  DropPackage,
  LookAtPackage,
  PickApp,      // the package is a version of the app `first`
  PickNewApp,   // or of none
  OfferVersion, // the version `first` of the app `second`, once more
  StartGoal,
  SaveGoal,
  Cancel,
  Approve,
  Decline,
  NextPage,
  PreviousPage,
  LockPinField, // at a device that is locked: what is typed for a way in (ADR-144)
  Unlock,       // by the way in of the kind `number`
  LockNow
};

struct Target
{
  Control control = Control::Panel;
  Crypto::Hash256 first{};
  Crypto::Hash256 second{};
  std::uint32_t number = 0;

  auto operator<=>(const Target&) const = default;
};

/// The number of each thing that was ever drawn, so that it has the same one in the next list. Beyond KEPT_MAX it starts
/// over, which a press that was on its way pays for by being on nothing.
class ItemNumbers
{
public:
  [[nodiscard]] std::uint32_t NumberOf(const Target& _target) noexcept;
  [[nodiscard]] std::optional<Target> TargetOf(std::uint32_t _number) const noexcept;

  static constexpr std::size_t KEPT_MAX = 65536;

private:
  std::map<Target, std::uint32_t> m_numbers;
  std::map<std::uint32_t, Target> m_targets;
  std::uint32_t m_last = 0;
};

namespace Palette
{
inline constexpr Drawing::Color GROUND{0xFFF4F5F7};
inline constexpr Drawing::Color SIDE{0xFFE8EBF1};
inline constexpr Drawing::Color CARD{0xFFFFFFFF};
inline constexpr Drawing::Color LINE{0xFFD3D9E4};
inline constexpr Drawing::Color INK{0xFF1B2433};
inline constexpr Drawing::Color QUIET{0xFF566176};
inline constexpr Drawing::Color ACTION{0xFF2456C8};
inline constexpr Drawing::Color ACTION_OVER{0xFF1C469F};
inline constexpr Drawing::Color ON_ACTION{0xFFFFFFFF};
inline constexpr Drawing::Color SOFT{0xFFE4EAF7};
inline constexpr Drawing::Color SOFT_OVER{0xFFD2DDF3};
inline constexpr Drawing::Color DANGER{0xFFA3211B};
inline constexpr Drawing::Color DANGER_SOFT{0xFFFBE6E4};
inline constexpr Drawing::Color DANGER_OVER{0xFFF5D0CC};
inline constexpr Drawing::Color GOOD{0xFF1D5C36};
inline constexpr Drawing::Color GOOD_SOFT{0xFFE1F1E7};
inline constexpr Drawing::Color NEUTRAL_SOFT{0xFFE9ECF2};
} // namespace Palette

struct TextLook
{
  std::int32_t sizeUnits = 14;
  std::uint32_t weight = 400;
  Drawing::Color color = Palette::INK;
};

enum class ButtonLook : std::uint8_t
{
  Main,
  Plain,
  Danger
};

/// A text that is being typed, in UTF-8.
struct TextField
{
  std::string text;
  std::uint32_t caret = 0; // in bytes, between two code points
  std::uint32_t anchor = 0;

  bool operator==(const TextField&) const = default;
};

inline constexpr std::int32_t LINE_UNITS_PER_16 = 22; // the height of a line, in sixteenths of the text's size
inline constexpr std::int32_t BUTTON_UNITS = 32;
inline constexpr std::int32_t FIELD_UNITS = 36;
inline constexpr std::int32_t MARK_UNITS = 24;

[[nodiscard]] std::int32_t LineHeight(std::int32_t _sizeUnits) noexcept;
/// No text of this size and weight is wider, in the letters there are.
[[nodiscard]] std::int32_t WidthAtMost(std::string_view _text, std::int32_t _sizeUnits, std::uint32_t _weight = 400) noexcept;
/// So many lines, or more than it takes, when it is broken between words.
[[nodiscard]] std::int32_t LinesAtMost(std::string_view _text, std::int32_t _widthUnits, const TextLook& _look) noexcept;

/// All measures are in units of 1/96 inch, from the corner of the item that is open.
class ListMaker
{
public:
  explicit ListMaker(ItemNumbers& _numbers) noexcept;

  struct Item
  {
    Drawing::Role role = Drawing::Role::Group;
    std::uint32_t states = 0;
    std::string name;
    std::string value;
    std::int32_t scrollUnits = 0;
    std::int32_t contentUnits = 0;
  };

  void Begin(const Target& _target, const Drawing::Rectangle& _box, Item _item) noexcept;
  void End() noexcept;
  /// How high what is inside the open item is, which is known once it is drawn.
  void SetContent(std::int32_t _heightUnits) noexcept;
  /// Gives the open item another size, once what is in it is drawn.
  void Resize(std::int32_t _widthUnits, std::int32_t _heightUnits) noexcept;
  /// A place in the list for a ground whose size is known later, under everything that is drawn after this.
  [[nodiscard]] std::size_t Reserve() noexcept;
  void FillReserved(std::size_t _place, const Drawing::Rectangle& _box, std::int32_t _radius, Drawing::Color _color) noexcept;

  void Fill(const Drawing::Rectangle& _box, std::int32_t _radius, Drawing::Color _color) noexcept;
  void Border(const Drawing::Rectangle& _box, std::int32_t _radius, Drawing::Color _color, std::int32_t _width = 1) noexcept;
  /// One line, that ends in an ellipsis where it doesn't fit.
  void Line(std::string_view _text, std::int32_t _x, std::int32_t _y, std::int32_t _width, const TextLook& _look) noexcept;
  /// As many lines as it takes, never cut. Returns the height to leave for it.
  [[nodiscard]] std::int32_t Paragraph(std::string_view _text, std::int32_t _x, std::int32_t _y, std::int32_t _width,
                                       const TextLook& _look) noexcept;

  /// Returns its width. The pointer that is over it and the keys that are on it are told by the caller.
  std::int32_t Button(const Target& _target, std::string_view _label, std::int32_t _x, std::int32_t _y, ButtonLook _look,
                      bool _isEnabled = true) noexcept;
  void Field(const Target& _target, const TextField& _field, std::string_view _hint, const Drawing::Rectangle& _box) noexcept;
  /// A word on a colored ground. Returns its width.
  std::int32_t Mark(std::string_view _text, std::int32_t _x, std::int32_t _y, Drawing::Color _ground, Drawing::Color _ink) noexcept;

  void SetFocus(const std::optional<Target>& _focus, const std::optional<Target>& _pointed) noexcept;
  /// What takes the keys, in the order it was drawn, and where each is from the corner of the list.
  struct Stop
  {
    Target target;
    std::int32_t top = 0;
    std::int32_t bottom = 0;
    std::uint32_t panel = 0; // the number of the innermost Panel it is in
  };
  [[nodiscard]] const std::vector<Stop>& Stops() const noexcept;

  /// The list's bytes, or nothing when it broke a rule, as with far too much to show.
  [[nodiscard]] std::optional<std::vector<std::uint8_t>> Take() noexcept;

private:
  void Centered(std::string_view _text, std::int32_t _y, std::int32_t _width, const TextLook& _look) noexcept;
  void DrawFocus(const Target& _target, std::int32_t _width, std::int32_t _height, std::int32_t _radius) noexcept;

  ItemNumbers& m_numbers;
  std::vector<Drawing::Command> m_commands;
  struct Open
  {
    std::size_t command = 0;
    std::int32_t top = 0;
    std::uint32_t panel = 0;
  };
  std::vector<Open> m_open;
  std::vector<Stop> m_stops;
  std::optional<Target> m_focus;
  std::optional<Target> m_pointed;
  std::uint32_t m_labels = 0;
};

[[nodiscard]] constexpr Drawing::Rectangle Units(std::int32_t _x, std::int32_t _y, std::int32_t _width, std::int32_t _height) noexcept
{
  return {.x = _x * Drawing::STEPS_PER_UNIT,
          .y = _y * Drawing::STEPS_PER_UNIT,
          .width = _width * Drawing::STEPS_PER_UNIT,
          .height = _height * Drawing::STEPS_PER_UNIT};
}

} // namespace Neuron::Views
