// Views/QuestionView.h
//
// A question of NeuronCore's own, on as many pages as it takes, and what counts as an answer to it (ADR-107).
//
// An answer is a press and its release on the same button of the same page, or a key pressed anew, while the screen says
// that every word of that page can be read and has been there long enough. A press that was lost is no answer. The yes is
// on the last page, so it can't be given without the others having been there, and the keys begin on the no.
#pragma once

#include "Encoding/RuntimeScreenCalls.h"
#include "Views/ListMaker.h"
#include "Views/SigningText.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Neuron::Views
{

enum class QuestionAnswer : std::uint8_t
{
  Approved = 1,
  Declined = 2
};

/// The room below the band, in units, and whether anyone sees it.
struct Room
{
  std::int32_t width = 1024;
  std::int32_t height = 720;

  bool operator==(const Room&) const = default;
};

class QuestionView
{
public:
  /// `_firstNumber` is above the number of every page that was ever shown. `_note` is said under the lines of the last
  /// page: with what the question is signed, where that is not a security key.
  QuestionView(QuestionText _text, std::string _note, std::uint64_t _firstNumber, const Room& _room) noexcept;

  void SetRoom(const Room& _room) noexcept;

  /// The question as it is now, for the picture with this number, or nothing where it can't be drawn at all.
  [[nodiscard]] std::optional<Encoding::RequestPicture> Draw(std::uint64_t _picture) noexcept;

  /// True when it has to be drawn again.
  [[nodiscard]] bool Take(const Encoding::TakeInput& _taken) noexcept;
  [[nodiscard]] std::optional<QuestionAnswer> Answer() const noexcept;

  /// The highest number of a page so far.
  [[nodiscard]] std::uint64_t LastNumber() const noexcept;

private:
  struct Page
  {
    std::size_t firstLine = 0;
    std::size_t endLine = 0;
    bool hasNote = false;
  };
  struct Press
  {
    std::uint64_t number = 0;
    Target target;
  };

  void BreakIntoPages() noexcept;
  void TurnTo(std::size_t _page) noexcept;
  void Act(const Target& _target) noexcept;
  [[nodiscard]] std::int32_t HeightOf(const QuestionLine& _line) const noexcept;
  [[nodiscard]] std::int32_t WidthOfBox() const noexcept;

  QuestionText m_text;
  std::string m_note;
  std::uint64_t m_number;
  Room m_room;
  std::vector<Page> m_pages;
  std::size_t m_page = 0;
  ItemNumbers m_numbers;
  Target m_focus{.control = Control::Decline};
  std::optional<Target> m_pointed;
  std::optional<Press> m_press;
  std::optional<QuestionAnswer> m_answer;
  std::optional<std::uint64_t> m_since; // the first picture this page was in, before which nothing answers it
};

} // namespace Neuron::Views
