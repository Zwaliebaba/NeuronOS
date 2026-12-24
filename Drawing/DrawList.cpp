// Drawing/DrawList.cpp
//
// The layout and the rules of each command are stated once, in a Describe function that the reader and the writer both
// run (ADR-120, after ADR-043). What holds between commands is checked after both, in FaultBetweenCommands.
#include "pch.h"
#include "Drawing/DrawList.h"
#include "CoreLibrary/ByteReader.h"
#include "CoreLibrary/ByteWriter.h"
#include "Drawing/Utf8.h"

#include <algorithm>
#include <string_view>
#include <type_traits>
#include <utility>

namespace Neuron::Drawing
{
namespace
{

/// Which parts of a Description are said, one bit each. They follow in this order.
struct Said
{
  static constexpr std::uint32_t NAME = 1u << 0u;
  static constexpr std::uint32_t VALUE = 1u << 1u;
  static constexpr std::uint32_t HELP = 1u << 2u;
  static constexpr std::uint32_t LANGUAGE = 1u << 3u;
  static constexpr std::uint32_t LABELED_BY = 1u << 4u;
  static constexpr std::uint32_t LEVEL = 1u << 5u;
  static constexpr std::uint32_t POSITION = 1u << 6u;
  static constexpr std::uint32_t SET_SIZE = 1u << 7u;
  static constexpr std::uint32_t RANGE = 1u << 8u;
  static constexpr std::uint32_t CONTENT_WIDTH = 1u << 9u;
  static constexpr std::uint32_t CONTENT_HEIGHT = 1u << 10u;
  static constexpr std::uint32_t ALL = (1u << 11u) - 1u;
};

class ListReader
{
public:
  static constexpr bool IS_READER = true;
  template <class T> using Field = T;

  explicit ListReader(std::span<const std::uint8_t> _bytes) noexcept
    : m_reader(_bytes)
  {
  }

  void U32(std::uint32_t& _value) noexcept
  {
    std::uint32_t value = 0;
    if (m_fault == ListFault::None && !m_reader.ReadU32(value))
    {
      m_fault = ListFault::Truncated;
    }
    // After a fault everything reads as 0, so what goes on by a count stops.
    _value = m_fault == ListFault::None ? value : 0;
  }

  void I32(std::int32_t& _value) noexcept
  {
    std::uint32_t value = 0;
    U32(value);
    _value = static_cast<std::int32_t>(value);
  }

  void Text(std::string& _text) noexcept
  {
    std::uint32_t byteCount = 0;
    U32(byteCount);
    std::span<const std::uint8_t> bytes;
    if (m_fault == ListFault::None && !m_reader.ReadBytes(byteCount, bytes))
    {
      m_fault = ListFault::Truncated;
    }
    if (m_fault != ListFault::None)
    {
      return;
    }
    const std::size_t paddingBytes = (4 - bytes.size() % 4) % 4;
    if (m_reader.RemainingBytes() < paddingBytes)
    {
      m_fault = ListFault::Truncated;
      return;
    }
    if (!m_reader.SkipZeroPadding(4))
    {
      m_fault = ListFault::BadPadding;
      return;
    }
    _text.assign(bytes.begin(), bytes.end());
    Require(IsUtf8(_text), ListFault::BadText);
  }

  /// Room for the next `_count` elements is made one at a time, so a count alone allocates nothing.
  template <class T, class DescribeElement> void Elements(std::vector<T>& _elements, DescribeElement _describeElement) noexcept
  {
    std::uint32_t count = 0;
    U32(count);
    for (std::uint32_t index = 0; index < count && m_fault == ListFault::None; ++index)
    {
      _describeElement(_elements.emplace_back());
    }
  }

  void Require(bool _holds, ListFault _fault) noexcept
  {
    if (m_fault == ListFault::None && !_holds)
    {
      m_fault = _fault;
    }
  }

  [[nodiscard]] ListFault Fault() const noexcept
  {
    return m_fault;
  }

  [[nodiscard]] bool IsAtEnd() const noexcept
  {
    return m_reader.RemainingBytes() == 0;
  }

private:
  CoreLibrary::ByteReader m_reader;
  ListFault m_fault = ListFault::None;
};

class ListWriter
{
public:
  static constexpr bool IS_READER = false;
  template <class T> using Field = const T;

  void U32(std::uint32_t _value) noexcept
  {
    m_writer.WriteU32(_value);
  }

  void I32(std::int32_t _value) noexcept
  {
    m_writer.WriteU32(static_cast<std::uint32_t>(_value));
  }

  void Text(std::string_view _text) noexcept
  {
    // A length that does not fit has a text that does not fit either.
    Require(_text.size() <= LIST_BYTES_MAX, ListFault::TooLarge);
    Require(IsUtf8(_text), ListFault::BadText);
    if (m_fault != ListFault::None)
    {
      return;
    }
    U32(static_cast<std::uint32_t>(_text.size()));
    for (const char character : _text)
    {
      m_writer.WriteU8(static_cast<std::uint8_t>(character));
    }
    m_writer.PadWithZeros(4);
  }

  template <class T, class DescribeElement> void Elements(const std::vector<T>& _elements, DescribeElement _describeElement) noexcept
  {
    Require(_elements.size() <= LIST_BYTES_MAX, ListFault::TooLarge);
    U32(static_cast<std::uint32_t>(std::min(_elements.size(), LIST_BYTES_MAX)));
    for (const T& element : _elements)
    {
      if (Fault() != ListFault::None)
      {
        return;
      }
      _describeElement(element);
    }
  }

  void Require(bool _holds, ListFault _fault) noexcept
  {
    if (m_fault == ListFault::None && !_holds)
    {
      m_fault = _fault;
    }
  }

  [[nodiscard]] ListFault Fault() const noexcept
  {
    return m_fault == ListFault::None && m_writer.Failed() ? ListFault::TooLarge : m_fault;
  }

  [[nodiscard]] std::vector<std::uint8_t> TakeBytes() noexcept
  {
    return m_writer.TakeBytes();
  }

private:
  CoreLibrary::ByteWriter m_writer{LIST_BYTES_MAX};
  ListFault m_fault = ListFault::None;
};

[[nodiscard]] constexpr bool IsCoordinate(std::int64_t _steps) noexcept
{
  return _steps >= -std::int64_t{COORDINATE_STEPS_MAX} && _steps <= COORDINATE_STEPS_MAX;
}

/// A choice between `_first` and `_last`, with nothing left out between them.
template <class Archive, class Choice>
void DescribeChoice(Archive& _archive, Choice& _choice, std::remove_const_t<Choice> _first, std::remove_const_t<Choice> _last) noexcept
{
  auto number = static_cast<std::uint32_t>(_choice);
  _archive.U32(number);
  _archive.Require(number >= static_cast<std::uint32_t>(_first) && number <= static_cast<std::uint32_t>(_last), ListFault::UnknownNumber);
  if constexpr (Archive::IS_READER)
  {
    if (_archive.Fault() == ListFault::None)
    {
      _choice = static_cast<Choice>(number);
    }
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Color>& _color) noexcept
{
  _archive.U32(_color.value);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Point>& _point) noexcept
{
  _archive.I32(_point.x);
  _archive.I32(_point.y);
  _archive.Require(IsCoordinate(_point.x) && IsCoordinate(_point.y), ListFault::CoordinateOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Rectangle>& _box) noexcept
{
  _archive.I32(_box.x);
  _archive.I32(_box.y);
  _archive.I32(_box.width);
  _archive.I32(_box.height);
  _archive.Require(IsCoordinate(_box.x) && IsCoordinate(_box.y), ListFault::CoordinateOutOfRange);
  _archive.Require(_box.width >= 0 && _box.height >= 0, ListFault::SizeOutOfRange);
  _archive.Require(IsCoordinate(std::int64_t{_box.x} + _box.width) && IsCoordinate(std::int64_t{_box.y} + _box.height),
                   ListFault::CoordinateOutOfRange);
}

[[nodiscard]] std::uint32_t SaidBy(const Description& _description) noexcept
{
  std::uint32_t said = 0;
  said |= _description.name.empty() ? 0u : Said::NAME;
  said |= _description.value.empty() ? 0u : Said::VALUE;
  said |= _description.help.empty() ? 0u : Said::HELP;
  said |= _description.language.empty() ? 0u : Said::LANGUAGE;
  said |= _description.labeledBy == 0 ? 0u : Said::LABELED_BY;
  said |= _description.level == 0 ? 0u : Said::LEVEL;
  said |= _description.position == 0 ? 0u : Said::POSITION;
  said |= _description.setSize == 0 ? 0u : Said::SET_SIZE;
  said |= _description.range ? Said::RANGE : 0u;
  said |= _description.contentWidthSteps == 0 ? 0u : Said::CONTENT_WIDTH;
  said |= _description.contentHeightSteps == 0 ? 0u : Said::CONTENT_HEIGHT;
  return said;
}

/// What is said is not empty, so that a description has one spelling.
template <class Archive> void DescribeSaid(Archive& _archive, bool _isSaid, typename Archive::template Field<std::string>& _text) noexcept
{
  if (_isSaid)
  {
    _archive.Text(_text);
    _archive.Require(!_text.empty(), ListFault::CountOutOfRange);
  }
}

template <class Archive>
void DescribeSaid(Archive& _archive, bool _isSaid, typename Archive::template Field<std::uint32_t>& _number) noexcept
{
  if (_isSaid)
  {
    _archive.U32(_number);
    _archive.Require(_number != 0, ListFault::CountOutOfRange);
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Range>& _range) noexcept
{
  _archive.I32(_range.minimum);
  _archive.I32(_range.maximum);
  _archive.I32(_range.value);
  _archive.Require(_range.minimum <= _range.value && _range.value <= _range.maximum, ListFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Description>& _description) noexcept
{
  std::uint32_t said = 0;
  if constexpr (!Archive::IS_READER)
  {
    said = SaidBy(_description);
  }
  _archive.U32(said);
  _archive.Require((said & ~Said::ALL) == 0, ListFault::UnknownNumber);
  DescribeSaid(_archive, (said & Said::NAME) != 0, _description.name);
  DescribeSaid(_archive, (said & Said::VALUE) != 0, _description.value);
  DescribeSaid(_archive, (said & Said::HELP) != 0, _description.help);
  DescribeSaid(_archive, (said & Said::LANGUAGE) != 0, _description.language);
  DescribeSaid(_archive, (said & Said::LABELED_BY) != 0, _description.labeledBy);
  DescribeSaid(_archive, (said & Said::LEVEL) != 0, _description.level);
  DescribeSaid(_archive, (said & Said::POSITION) != 0, _description.position);
  DescribeSaid(_archive, (said & Said::SET_SIZE) != 0, _description.setSize);
  if constexpr (Archive::IS_READER)
  {
    if ((said & Said::RANGE) != 0)
    {
      Describe(_archive, _description.range.emplace());
    }
  }
  else if (_description.range)
  {
    Describe(_archive, *_description.range);
  }
  DescribeSaid(_archive, (said & Said::CONTENT_WIDTH) != 0, _description.contentWidthSteps);
  DescribeSaid(_archive, (said & Said::CONTENT_HEIGHT) != 0, _description.contentHeightSteps);
  _archive.Require(_description.setSize == 0 || _description.position <= _description.setSize, ListFault::Contradiction);
}

[[nodiscard]] constexpr bool HasBoth(std::uint32_t _states, std::uint32_t _both) noexcept
{
  return (_states & _both) == _both;
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BeginItem>& _item) noexcept
{
  _archive.U32(_item.id);
  _archive.Require(_item.id != 0, ListFault::BadItem);
  DescribeChoice(_archive, _item.role, Role::None, Role::Last);
  _archive.U32(_item.states);
  _archive.Require((_item.states & ~ItemState::ALL) == 0, ListFault::UnknownNumber);
  _archive.Require(!HasBoth(_item.states, ItemState::CHECKED | ItemState::PARTLY_CHECKED), ListFault::Contradiction);
  _archive.Require(!HasBoth(_item.states, ItemState::EXPANDED | ItemState::COLLAPSED), ListFault::Contradiction);
  _archive.Require((_item.states & ItemState::FOCUSED) == 0 || (_item.states & ItemState::FOCUSABLE) != 0, ListFault::Contradiction);
  Describe(_archive, _item.box);
  Describe(_archive, _item.scroll);
  Describe(_archive, _item.description);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<EndItem>& /*_end*/) noexcept {}

template <class Archive> void DescribeRadius(Archive& _archive, typename Archive::template Field<std::int32_t>& _radiusSteps) noexcept
{
  _archive.I32(_radiusSteps);
  _archive.Require(_radiusSteps >= 0 && _radiusSteps <= COORDINATE_STEPS_MAX, ListFault::SizeOutOfRange);
}

template <class Archive> void DescribeWidth(Archive& _archive, typename Archive::template Field<std::int32_t>& _widthSteps) noexcept
{
  _archive.I32(_widthSteps);
  _archive.Require(_widthSteps > 0 && _widthSteps <= STROKE_WIDTH_STEPS_MAX, ListFault::SizeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FillRectangle>& _fill) noexcept
{
  Describe(_archive, _fill.box);
  DescribeRadius(_archive, _fill.radiusSteps);
  Describe(_archive, _fill.color);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DrawBorder>& _border) noexcept
{
  Describe(_archive, _border.box);
  DescribeRadius(_archive, _border.radiusSteps);
  DescribeWidth(_archive, _border.widthSteps);
  Describe(_archive, _border.color);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Segment>& _segment) noexcept
{
  DescribeChoice(_archive, _segment.kind, SegmentKind::Line, SegmentKind::Cubic);
  if (_segment.kind != SegmentKind::Line)
  {
    Describe(_archive, _segment.first);
  }
  if (_segment.kind == SegmentKind::Cubic)
  {
    Describe(_archive, _segment.second);
  }
  Describe(_archive, _segment.end);
  // A point that the kind does not use is left at zero, or two lists would be told apart that are written alike.
  _archive.Require(_segment.kind != SegmentKind::Line || _segment.first == Point{}, ListFault::Contradiction);
  _archive.Require(_segment.kind == SegmentKind::Cubic || _segment.second == Point{}, ListFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Path>& _path) noexcept
{
  _archive.Elements(_path,
                    [&_archive](typename Archive::template Field<Contour>& _contour) noexcept
                    {
                      Describe(_archive, _contour.start);
                      std::uint32_t closed = _contour.isClosed ? 1 : 0;
                      _archive.U32(closed);
                      _archive.Require(closed <= 1, ListFault::UnknownNumber);
                      if constexpr (Archive::IS_READER)
                      {
                        _contour.isClosed = closed == 1;
                      }
                      _archive.Elements(_contour.segments, [&_archive](typename Archive::template Field<Segment>& _segment) noexcept
                                        { Describe(_archive, _segment); });
                    });
  _archive.Require(!_path.empty(), ListFault::CountOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FillPath>& _fill) noexcept
{
  Describe(_archive, _fill.color);
  Describe(_archive, _fill.path);
  // What is filled is closed, so an open contour would be a second way to say the same.
  _archive.Require(std::ranges::all_of(_fill.path, &Contour::isClosed), ListFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StrokePath>& _stroke) noexcept
{
  DescribeWidth(_archive, _stroke.widthSteps);
  Describe(_archive, _stroke.color);
  Describe(_archive, _stroke.path);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TextStyle>& _style) noexcept
{
  DescribeChoice(_archive, _style.family, FontFamily::Standard, FontFamily::Monospaced);
  _archive.U32(_style.weight);
  _archive.Require(_style.weight >= FONT_WEIGHT_MIN && _style.weight <= FONT_WEIGHT_MAX, ListFault::SizeOutOfRange);
  DescribeChoice(_archive, _style.slant, FontSlant::Upright, FontSlant::Italic);
  _archive.U32(_style.sizeSteps);
  _archive.Require(_style.sizeSteps >= TEXT_SIZE_STEPS_MIN && _style.sizeSteps <= TEXT_SIZE_STEPS_MAX, ListFault::SizeOutOfRange);
  Describe(_archive, _style.color);
  _archive.U32(_style.decorations);
  _archive.Require((_style.decorations & ~TextStyle::DECORATION_ALL) == 0, ListFault::UnknownNumber);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TextSelection>& _selection) noexcept
{
  _archive.U32(_selection.anchorBytes);
  _archive.U32(_selection.caretBytes);
  Describe(_archive, _selection.background);
  Describe(_archive, _selection.caretColor);
}

/// Whether `_offsetBytes`, from the start of the whole text, is between two code points of it.
[[nodiscard]] bool IsPlaceInText(const std::vector<TextRun>& _runs, std::uint32_t _offsetBytes) noexcept
{
  std::size_t restBytes = _offsetBytes;
  for (const TextRun& run : _runs)
  {
    if (restBytes <= run.text.size())
    {
      return IsCodePointBoundary(run.text, restBytes);
    }
    restBytes -= run.text.size();
  }
  return false;
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TextBlock>& _text) noexcept
{
  Describe(_archive, _text.origin);
  _archive.I32(_text.widthSteps);
  _archive.Require(_text.widthSteps >= 0, ListFault::SizeOutOfRange);
  _archive.Require(IsCoordinate(std::int64_t{_text.origin.x} + _text.widthSteps), ListFault::CoordinateOutOfRange);
  DescribeChoice(_archive, _text.alignment, TextAlignment::Start, TextAlignment::End);
  DescribeChoice(_archive, _text.wrap, TextWrap::None, TextWrap::Words);
  DescribeChoice(_archive, _text.overflow, TextOverflow::Show, TextOverflow::Ellipsis);
  _archive.U32(_text.lineCountMax);
  _archive.U32(_text.lineHeightSteps);
  _archive.Require(_text.lineHeightSteps <= LINE_HEIGHT_STEPS_MAX, ListFault::SizeOutOfRange);
  std::uint32_t hasSelection = _text.selection ? 1 : 0;
  _archive.U32(hasSelection);
  _archive.Require(hasSelection <= 1, ListFault::UnknownNumber);
  if constexpr (Archive::IS_READER)
  {
    if (hasSelection == 1)
    {
      Describe(_archive, _text.selection.emplace());
    }
  }
  else if (_text.selection)
  {
    Describe(_archive, *_text.selection);
  }
  _archive.Elements(_text.runs,
                    [&_archive](typename Archive::template Field<TextRun>& _run) noexcept
                    {
                      Describe(_archive, _run.style);
                      _archive.Text(_run.text);
                    });
  _archive.Require(!_text.runs.empty(), ListFault::CountOutOfRange);
  _archive.Require(_text.runs.size() == 1 ||
                     std::ranges::none_of(_text.runs, [](const TextRun& _run) noexcept { return _run.text.empty(); }),
                   ListFault::CountOutOfRange);
  if (_text.selection)
  {
    _archive.Require(IsPlaceInText(_text.runs, _text.selection->anchorBytes) && IsPlaceInText(_text.runs, _text.selection->caretBytes),
                     ListFault::BadText);
  }
}

/// Adds the command with `_number`, which is its place in Command from 1.
template <std::size_t Place = 0> void ReadCommand(ListReader& _reader, std::uint32_t _number, std::vector<Command>& _outCommands) noexcept
{
  if constexpr (Place == std::variant_size_v<Command>)
  {
    _reader.Require(false, ListFault::UnknownNumber);
  }
  else if (_number == Place + 1)
  {
    std::variant_alternative_t<Place, Command> command;
    Describe(_reader, command);
    _outCommands.emplace_back(std::move(command));
  }
  else
  {
    ReadCommand<Place + 1>(_reader, _number, _outCommands);
  }
}

template <std::size_t Place = 0> void WriteCommand(ListWriter& _writer, const Command& _command) noexcept
{
  if constexpr (Place < std::variant_size_v<Command>)
  {
    if (const auto* command = std::get_if<Place>(&_command))
    {
      _writer.U32(static_cast<std::uint32_t>(Place + 1));
      Describe(_writer, *command);
      return;
    }
    WriteCommand<Place + 1>(_writer, _command);
  }
}

void WriteCommands(ListWriter& _writer, std::span<const Command> _commands) noexcept
{
  _writer.U32(DRAW_LIST_VERSION);
  for (const Command& command : _commands)
  {
    if (_writer.Fault() != ListFault::None)
    {
      return;
    }
    WriteCommand(_writer, command);
  }
}

[[nodiscard]] std::size_t SegmentCount(const Path& _path) noexcept
{
  std::size_t count = 0;
  for (const Contour& contour : _path)
  {
    // A contour costs something without a segment too: a stroked one is a dot.
    count += contour.segments.size() + 1;
  }
  return count;
}

/// The rules that no command can be held to by itself.
class ListChecker
{
public:
  void Check(const Command& _command) noexcept
  {
    if (const auto* item = std::get_if<BeginItem>(&_command))
    {
      Begin(*item);
      return;
    }
    if (std::holds_alternative<EndItem>(_command))
    {
      Require(!m_open.empty(), ListFault::BadNesting);
      if (!m_open.empty())
      {
        m_open.pop_back();
      }
      return;
    }
    Require(!m_open.empty(), ListFault::BadNesting);
    if (const auto* fill = std::get_if<FillPath>(&_command))
    {
      m_segmentCount += SegmentCount(fill->path);
    }
    else if (const auto* stroke = std::get_if<StrokePath>(&_command))
    {
      m_segmentCount += SegmentCount(stroke->path);
    }
    Require(m_segmentCount <= PATH_SEGMENT_COUNT_MAX, ListFault::CountOutOfRange);
  }

  [[nodiscard]] ListFault Finish() noexcept
  {
    Require(m_open.empty(), ListFault::BadNesting);
    std::ranges::sort(m_ids);
    Require(std::ranges::adjacent_find(m_ids) == m_ids.end(), ListFault::BadItem);
    Require(std::ranges::all_of(m_labels, [this](std::uint32_t _id) noexcept { return std::ranges::binary_search(m_ids, _id); }),
            ListFault::BadItem);
    return m_fault;
  }

private:
  /// An item that has begun and not ended: its origin, and whether what is typed there is secret.
  struct OpenItem
  {
    std::int64_t x = 0;
    std::int64_t y = 0;
    bool isSecret = false;
  };

  void Begin(const BeginItem& _item) noexcept
  {
    Require(m_open.size() < ITEM_DEPTH_MAX, ListFault::BadNesting);
    Require(m_ids.size() < ITEM_COUNT_MAX, ListFault::CountOutOfRange);
    if ((_item.states & ItemState::FOCUSED) != 0)
    {
      Require(!m_hasFocus, ListFault::Contradiction);
      m_hasFocus = true;
    }
    if (_item.description.labeledBy != 0)
    {
      Require(_item.description.labeledBy != _item.id, ListFault::BadItem);
      m_labels.push_back(_item.description.labeledBy);
    }
    m_ids.push_back(_item.id);
    const OpenItem outer = m_open.empty() ? OpenItem{} : m_open.back();
    const OpenItem inner{.x = outer.x + _item.box.x - _item.scroll.x,
                         .y = outer.y + _item.box.y - _item.scroll.y,
                         .isSecret = outer.isSecret || (_item.states & ItemState::SECRET) != 0};
    Require(!inner.isSecret || _item.description.value.empty(), ListFault::Contradiction);
    Require(IsCoordinate(inner.x) && IsCoordinate(inner.y), ListFault::CoordinateOutOfRange);
    m_open.push_back(inner);
  }

  void Require(bool _holds, ListFault _fault) noexcept
  {
    if (m_fault == ListFault::None && !_holds)
    {
      m_fault = _fault;
    }
  }

  std::vector<OpenItem> m_open;
  std::vector<std::uint32_t> m_ids;
  std::vector<std::uint32_t> m_labels;
  std::size_t m_segmentCount = 0;
  bool m_hasFocus = false;
  ListFault m_fault = ListFault::None;
};

[[nodiscard]] ListFault FaultBetweenCommands(std::span<const Command> _commands) noexcept
{
  if (_commands.size() > COMMAND_COUNT_MAX)
  {
    return ListFault::CountOutOfRange;
  }
  ListChecker checker;
  for (const Command& command : _commands)
  {
    checker.Check(command);
  }
  return checker.Finish();
}

} // namespace

DrawList::DrawList(std::vector<Command> _commands) noexcept
  : m_commands(std::move(_commands))
{
}

std::expected<DrawList, ListFault> DrawList::Read(std::span<const std::uint8_t> _bytes) noexcept
{
  if (_bytes.size() > LIST_BYTES_MAX)
  {
    return std::unexpected(ListFault::TooLarge);
  }
  ListReader reader(_bytes);
  std::uint32_t version = 0;
  reader.U32(version);
  reader.Require(version == DRAW_LIST_VERSION, ListFault::UnsupportedVersion);
  std::vector<Command> commands;
  while (reader.Fault() == ListFault::None && !reader.IsAtEnd())
  {
    reader.Require(commands.size() < COMMAND_COUNT_MAX, ListFault::CountOutOfRange);
    std::uint32_t number = 0;
    reader.U32(number);
    if (reader.Fault() == ListFault::None)
    {
      ReadCommand(reader, number, commands);
    }
  }
  if (reader.Fault() != ListFault::None)
  {
    return std::unexpected(reader.Fault());
  }
  if (const ListFault fault = FaultBetweenCommands(commands); fault != ListFault::None)
  {
    return std::unexpected(fault);
  }
  return DrawList(std::move(commands));
}

std::expected<DrawList, ListFault> DrawList::Make(std::vector<Command> _commands) noexcept
{
  ListWriter writer;
  WriteCommands(writer, _commands);
  if (writer.Fault() != ListFault::None)
  {
    return std::unexpected(writer.Fault());
  }
  if (const ListFault fault = FaultBetweenCommands(_commands); fault != ListFault::None)
  {
    return std::unexpected(fault);
  }
  return DrawList(std::move(_commands));
}

std::vector<std::uint8_t> DrawList::Write() const noexcept
{
  ListWriter writer;
  WriteCommands(writer, m_commands);
  return writer.TakeBytes();
}

std::span<const Command> DrawList::Commands() const noexcept
{
  return m_commands;
}

} // namespace Neuron::Drawing
