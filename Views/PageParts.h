// Views/PageParts.h
//
// What the pages of the workspace's view have in common: how their text looks, and buttons in a row.
#pragma once

#include "Views/ListMaker.h"
#include "Views/ShownKeyStep.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace Neuron::Views
{

inline constexpr std::int32_t MARGIN = 24;
inline constexpr std::int32_t CARD_PADDING = 14;
inline constexpr std::int32_t GAP = 10;
inline constexpr std::int32_t NUMBER_FIELD_WIDTH = 460; // for 25 signs in groups

inline constexpr TextLook TITLE{.sizeUnits = 24, .weight = 700, .color = Palette::INK};
inline constexpr TextLook SECTION{.sizeUnits = 13, .weight = 700, .color = Palette::QUIET};
inline constexpr TextLook CODE{.sizeUnits = 40, .weight = 700, .color = Palette::INK};
inline constexpr TextLook BOLD{.sizeUnits = 15, .weight = 700, .color = Palette::INK};
inline constexpr TextLook TEXT{.sizeUnits = 14, .weight = 400, .color = Palette::INK};
inline constexpr TextLook QUIET{.sizeUnits = 13, .weight = 400, .color = Palette::QUIET};

[[nodiscard]] inline ListMaker::Item Plain(Drawing::Role _role, std::string _name = {}, std::uint32_t _states = 0) noexcept
{
  return {.role = _role, .states = _states, .name = std::move(_name), .value = {}, .scrollUnits = 0, .contentUnits = 0};
}

/// Buttons beside each other, and on the next row where there is no room.
class ButtonRow
{
public:
  ButtonRow(ListMaker& _maker, std::int32_t _x, std::int32_t _y, std::int32_t _width) noexcept
    : m_maker(_maker),
      m_left(_x),
      m_x(_x),
      m_y(_y),
      m_width(_width)
  {
  }

  void Add(const Target& _target, std::string_view _label, ButtonLook _look = ButtonLook::Plain) noexcept
  {
    const std::int32_t width = WidthAtMost(_label, 14, 700) + 24;
    if (m_x != m_left && m_x + width > m_left + m_width)
    {
      m_x = m_left;
      m_y += BUTTON_UNITS + 8;
    }
    m_x += m_maker.Button(_target, _label, m_x, m_y, _look) + 8;
  }
  /// The first line below them.
  [[nodiscard]] std::int32_t Below() const noexcept
  {
    return m_x == m_left ? m_y : m_y + BUTTON_UNITS + 8;
  }

private:
  ListMaker& m_maker;
  std::int32_t m_left;
  std::int32_t m_x;
  std::int32_t m_y;
  std::int32_t m_width;
};

/// What the person is to do with a security key, and how high that is.
[[nodiscard]] std::int32_t KeyStepHeight(const ShownKeyStep& _step, std::int32_t _width) noexcept;
void DrawKeyStep(ListMaker& _maker, const ShownKeyStep& _step, std::int32_t _x, std::int32_t _y, std::int32_t _width) noexcept;

/// Without the spaces around it.
[[nodiscard]] inline std::string Trimmed(std::string_view _text) noexcept
{
  const std::size_t first = _text.find_first_not_of(' ');
  return first == std::string_view::npos ? std::string() : std::string(_text.substr(first, _text.find_last_not_of(' ') - first + 1));
}

/// A number of so many digits as it is read out, in two halves: "012 345".
[[nodiscard]] inline std::string DigitWords(std::uint32_t _number, std::size_t _count) noexcept
{
  std::string digits = std::to_string(_number);
  digits.insert(0, digits.size() < _count ? _count - digits.size() : 0, '0');
  digits.insert(digits.size() / 2, 1, ' ');
  return digits;
}

/// A number of so many digits, with or without the spaces it is shown with.
[[nodiscard]] inline std::optional<std::uint32_t> ReadDigits(std::string_view _text, std::size_t _count) noexcept
{
  std::uint32_t value = 0;
  std::size_t count = 0;
  for (const char character : _text)
  {
    if (character == ' ')
    {
      continue;
    }
    if (character < '0' || character > '9' || count == _count)
    {
      return std::nullopt;
    }
    value = value * 10 + static_cast<std::uint32_t>(character - '0');
    ++count;
  }
  return count == _count ? std::optional(value) : std::nullopt;
}

} // namespace Neuron::Views
