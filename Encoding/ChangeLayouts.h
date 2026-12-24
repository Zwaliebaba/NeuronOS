// Encoding/ChangeLayouts.h
//
// The layout of what an object's creation declares, which the change that creates it and the request for that change
// share. Like Encoding/Layout.h, this header is for the .cpp files of Encoding.
#pragma once

#include "Encoding/Change.h"
#include "Encoding/SharedLayouts.h"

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

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CreateObject>& _creation) noexcept
{
  DescribeChoice(_archive, _creation.mode);
  _archive.U32(_creation.objectType);
  _archive.Require(_creation.objectType != 0, EncodingFault::UnknownNumber);
  _archive.Optional(_creation.owningTask, [&_archive](auto& _task) { DescribeName(_archive, _task); });
  _archive.Optional(_creation.binding, [&_archive](auto& _binding) { Describe(_archive, _binding); });
}

} // namespace Neuron::Encoding
