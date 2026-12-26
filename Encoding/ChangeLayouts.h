// Encoding/ChangeLayouts.h
//
// The layout of what an object's creation declares, which the change that creates it and the request for that change
// share. Like Encoding/Layout.h, this header is for the .cpp files of Encoding.
#pragma once

#include "Encoding/Change.h"
#include "Encoding/SharedLayouts.h"

#include <cstdint>
#include <variant>

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DecidedByOneDevice>& _mode) noexcept
{
  DescribeName(_archive, _mode.device);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SingleWriter>& _mode) noexcept
{
  DescribeName(_archive, _mode.device);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ActiveBinding>& _binding) noexcept
{
  DescribeName(_archive, _binding.app);
  DescribeName(_archive, _binding.component);
  DescribeName(_archive, _binding.exportedInterface);
}

/// The number of the mode of an object that one device decides and whose every version is its whole value (ADR-130).
/// The mode's own numbers are its places in ConsistencyMode, counted from 1. This one follows them, and its body is that
/// of DecidedByOneDevice. So the same creation has one encoding, and a reader that knows three modes refuses a fourth.
inline constexpr std::uint8_t WHOLE_VALUE_MODE_NUMBER = 4;
static_assert(std::variant_size_v<ConsistencyMode> + 1 == WHOLE_VALUE_MODE_NUMBER);

inline void DescribeModeNumber(LayoutWriter& _archive, const CreateObject& _creation) noexcept
{
  _archive.Require(!_creation.isEachVersionWhole || std::holds_alternative<DecidedByOneDevice>(_creation.mode),
                   EncodingFault::Contradiction);
  _archive.U8(_creation.isEachVersionWhole ? WHOLE_VALUE_MODE_NUMBER : static_cast<std::uint8_t>(_creation.mode.index() + 1));
}

inline void DescribeModeNumber(LayoutReader& _archive, CreateObject& _outCreation) noexcept
{
  std::uint8_t number = 0;
  _archive.U8(number);
  _archive.Require(number >= 1 && number <= WHOLE_VALUE_MODE_NUMBER, EncodingFault::UnknownNumber);
  _outCreation.isEachVersionWhole = number == WHOLE_VALUE_MODE_NUMBER;
  switch (number)
  {
  case 1:
    _outCreation.mode = MergeMode{};
    break;
  case 3:
    _outCreation.mode = SingleWriter{};
    break;
  default:
    _outCreation.mode = DecidedByOneDevice{};
    break;
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CreateObject>& _creation) noexcept
{
  DescribeModeNumber(_archive, _creation);
  _archive.ChoiceBody(_creation.mode);
  _archive.U32(_creation.objectType);
  _archive.Require(_creation.objectType != 0, EncodingFault::UnknownNumber);
  _archive.Optional(_creation.owningTask, [&_archive](auto& _task) { DescribeName(_archive, _task); });
  _archive.Optional(_creation.binding, [&_archive](auto& _binding) { Describe(_archive, _binding); });
  // Judged here, so that every device refuses the same creations whoever made them: a task's journal or an audit log
  // that said so would lose its past.
  _archive.Require(!_creation.isEachVersionWhole || MayEachVersionBeWhole(_creation), EncodingFault::Contradiction);
}

} // namespace Neuron::Encoding
