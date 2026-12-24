// Drawing/DrawList.h
//
// What a view hands over to be drawn: a list of commands, and never pixels, because an app's code is interpreted
// (ADR-120). The commands are a tree of items in the order they are drawn. An item says what it is and what it is
// called, and everything drawn belongs to one, so a point can be traced back and the screen can be told in words.
//
// The list came from an app. A DrawList exists only if every rule here holds, so nothing behind it checks again.
#pragma once

#include "Drawing/Color.h"
#include "Drawing/Geometry.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace Neuron::Drawing
{

inline constexpr std::uint32_t DRAW_LIST_VERSION = 1;
inline constexpr std::size_t LIST_BYTES_MAX = std::size_t{1} << 20u;
inline constexpr std::size_t COMMAND_COUNT_MAX = 65536;
inline constexpr std::size_t ITEM_COUNT_MAX = 16384;
inline constexpr std::size_t ITEM_DEPTH_MAX = 64;
/// The segments of all paths of a list together.
inline constexpr std::size_t PATH_SEGMENT_COUNT_MAX = 16384;
inline constexpr std::int32_t STROKE_WIDTH_STEPS_MAX = 1024 * STEPS_PER_UNIT;
inline constexpr std::uint32_t TEXT_SIZE_STEPS_MIN = STEPS_PER_UNIT;
inline constexpr std::uint32_t TEXT_SIZE_STEPS_MAX = 1024 * STEPS_PER_UNIT;
inline constexpr std::uint32_t LINE_HEIGHT_STEPS_MAX = 4 * TEXT_SIZE_STEPS_MAX;
inline constexpr std::uint32_t FONT_WEIGHT_MIN = 1;
inline constexpr std::uint32_t FONT_WEIGHT_MAX = 1000;

/// The first rule that a list breaks.
enum class ListFault : std::uint32_t
{
  None = 0,
  Truncated,            // the bytes end inside a command
  TooLarge,             // more bytes than a list may have
  UnsupportedVersion,   // a version this build does not know
  UnknownNumber,        // a command, a role, a state or another choice that this version does not list
  CountOutOfRange,      // too many commands, items, segments, or a path or a text with nothing in it
  SizeOutOfRange,       // a size, a width or a weight that is not allowed
  CoordinateOutOfRange, // a point further out than COORDINATE_STEPS_MAX, by itself or with the items around it
  BadText,              // text that is not UTF-8, or a place in it that is not between two code points
  BadPadding,           // a byte that only fills up and is not zero
  BadNesting,           // an end without a begin, a begin without an end, items too deep, or drawing outside every item
  BadItem,              // an item numbered 0, a number used twice, or a label that is not there
  Contradiction         // two things that are each allowed and can't both be so
};

/// What an item is. The list is closed: another role takes a new version (ADR-120).
enum class Role : std::uint32_t
{
  None = 0,   // holds other items together and has nothing to say
  Decoration, // to look at only; what is inside it is not told either
  Window,
  Dialog,
  Group,
  Heading,
  Text,
  Image,
  Button,
  Link,
  CheckBox,
  RadioButton,
  Switch,
  TextField,
  Slider,
  ProgressBar,
  List,
  ListItem,
  Table,
  TableRow,
  TableCell,
  ColumnHeader,
  RowHeader,
  Tree,
  TreeItem,
  TabList,
  Tab,
  TabPanel,
  Menu,
  MenuItem,
  Separator,
  Status, // tells how things stand, and is read out when it changes
  Alert,  // the same, at once
  Last = Alert
};

/// The state of an item, one bit each.
struct ItemState
{
  static constexpr std::uint32_t DISABLED = 1u << 0u;
  static constexpr std::uint32_t FOCUSABLE = 1u << 1u;
  static constexpr std::uint32_t FOCUSED = 1u << 2u;    // one item of a list at most
  static constexpr std::uint32_t ACTIONABLE = 1u << 3u; // something happens when it is pressed
  static constexpr std::uint32_t SELECTED = 1u << 4u;
  static constexpr std::uint32_t CHECKED = 1u << 5u;
  static constexpr std::uint32_t PARTLY_CHECKED = 1u << 6u;
  static constexpr std::uint32_t EXPANDED = 1u << 7u;
  static constexpr std::uint32_t COLLAPSED = 1u << 8u;
  static constexpr std::uint32_t READ_ONLY = 1u << 9u;
  static constexpr std::uint32_t REQUIRED = 1u << 10u;
  static constexpr std::uint32_t INVALID = 1u << 11u;
  static constexpr std::uint32_t BUSY = 1u << 12u;
  static constexpr std::uint32_t MODAL = 1u << 13u;
  static constexpr std::uint32_t SECRET = 1u << 14u; // what is typed there, or in an item inside it, is never told
  /// The two that say how the item behaves on the screen and not what it is.
  static constexpr std::uint32_t CLIPS = 1u << 15u;                // nothing inside it is drawn or found outside its box
  static constexpr std::uint32_t LETS_POINTER_THROUGH = 1u << 16u; // its box takes no pointer; the items inside it do
  static constexpr std::uint32_t ALL = (1u << 17u) - 1u;
};

struct Range
{
  std::int32_t minimum = 0;
  std::int32_t maximum = 0;
  std::int32_t value = 0;

  bool operator==(const Range&) const = default;
};

/// An item in words, for whoever does not see the screen. What is empty or 0 is not said.
struct Description
{
  std::string name;
  std::string value;
  std::string help;
  std::string language;        // as in the web's language tags; it holds for the items inside too
  std::uint32_t labeledBy = 0; // the item whose name is this one's
  std::uint32_t level = 0;     // of a heading or in a tree, from 1
  std::uint32_t position = 0;  // among its like, from 1
  std::uint32_t setSize = 0;   // how many there are, also those that are not in the list
  std::optional<Range> range;
  std::uint32_t contentWidthSteps = 0; // of what is scrolled inside it
  std::uint32_t contentHeightSteps = 0;

  bool operator==(const Description&) const = default;
};

/// Begins an item. What follows, up to its EndItem, is inside it and has its origin at the box's corner less `scroll`.
struct BeginItem
{
  std::uint32_t id = 0; // not 0, and the same in the next list for the same thing
  Role role = Role::None;
  std::uint32_t states = 0;
  Rectangle box;
  Point scroll;
  Description description;

  bool operator==(const BeginItem&) const = default;
};

struct EndItem
{
  bool operator==(const EndItem&) const = default;
};

/// A filled rectangle. A radius of more than half a side is drawn as half that side.
struct FillRectangle
{
  Rectangle box;
  std::int32_t radiusSteps = 0;
  Color color;

  bool operator==(const FillRectangle&) const = default;
};

/// A line around the inside of a rectangle.
struct DrawBorder
{
  Rectangle box;
  std::int32_t radiusSteps = 0;
  std::int32_t widthSteps = STEPS_PER_UNIT;
  Color color;

  bool operator==(const DrawBorder&) const = default;
};

/// The inside of closed contours, by the nonzero rule: a contour that runs the other way inside another makes a hole.
struct FillPath
{
  Color color;
  Path path;

  bool operator==(const FillPath&) const = default;
};

/// A line along contours, with round ends and corners. A contour without a segment is a dot.
struct StrokePath
{
  std::int32_t widthSteps = STEPS_PER_UNIT;
  Color color;
  Path path;

  bool operator==(const StrokePath&) const = default;
};

enum class FontFamily : std::uint32_t
{
  Standard = 1,
  Monospaced = 2
};

enum class FontSlant : std::uint32_t
{
  Upright = 1,
  Italic = 2
};

/// How a run of text looks. The font is asked for and not named: which one is used is the host's (Drawing/FontSet.h).
struct TextStyle
{
  static constexpr std::uint32_t UNDERLINED = 1u << 0u;
  static constexpr std::uint32_t STRUCK_THROUGH = 1u << 1u;
  static constexpr std::uint32_t DECORATION_ALL = UNDERLINED | STRUCK_THROUGH;

  FontFamily family = FontFamily::Standard;
  std::uint32_t weight = 400;
  FontSlant slant = FontSlant::Upright;
  std::uint32_t sizeSteps = 14 * STEPS_PER_UNIT;
  Color color;
  std::uint32_t decorations = 0;

  bool operator==(const TextStyle&) const = default;
};

struct TextRun
{
  TextStyle style;
  std::string text; // UTF-8, and empty only when it is the one run

  bool operator==(const TextRun&) const = default;
};

enum class TextAlignment : std::uint32_t
{
  Start = 1,
  Center = 2,
  End = 3
};

enum class TextWrap : std::uint32_t
{
  None = 1, // a line ends at a line feed alone
  Words = 2
};

/// What is seen of text that does not fit its width, or its number of lines.
enum class TextOverflow : std::uint32_t
{
  Show = 1,
  Ellipsis = 2
};

/// The selected part of a text, and the caret. Places are bytes from the start of the whole text.
struct TextSelection
{
  std::uint32_t anchorBytes = 0; // where selecting began, after the caret or before it
  std::uint32_t caretBytes = 0;
  Color background;
  Color caretColor; // with an alpha of 0 there is no caret to see

  bool operator==(const TextSelection&) const = default;
};

/// Text, laid out here: a view does not know how wide a letter is.
struct TextBlock
{
  Point origin; // the top left
  std::int32_t widthSteps = 0;
  TextAlignment alignment = TextAlignment::Start;
  TextWrap wrap = TextWrap::None;
  TextOverflow overflow = TextOverflow::Show;
  std::uint32_t lineCountMax = 0;    // 0 for as many as it takes
  std::uint32_t lineHeightSteps = 0; // 0 for what the fonts ask for
  std::optional<TextSelection> selection;
  std::vector<TextRun> runs;

  bool operator==(const TextBlock&) const = default;
};

using Command = std::variant<BeginItem, EndItem, FillRectangle, DrawBorder, FillPath, StrokePath, TextBlock>;

class DrawList
{
public:
  /// The list that `_bytes` say, if they obey every rule.
  [[nodiscard]] static std::expected<DrawList, ListFault> Read(std::span<const std::uint8_t> _bytes) noexcept;

  /// The list of `_commands`, under the same rules.
  [[nodiscard]] static std::expected<DrawList, ListFault> Make(std::vector<Command> _commands) noexcept;

  /// The one spelling of this list: what it was read from, if it was read.
  [[nodiscard]] std::vector<std::uint8_t> Write() const noexcept;

  [[nodiscard]] std::span<const Command> Commands() const noexcept;

  bool operator==(const DrawList&) const = default;

private:
  explicit DrawList(std::vector<Command> _commands) noexcept;

  std::vector<Command> m_commands;
};

} // namespace Neuron::Drawing
