// Encoding/MachineLayouts.h
//
// The layout of a machine that is not yours, which the broker's list and the request to change it share. Like
// Encoding/Layout.h, this header is for the .cpp files of Encoding.
#pragma once

#include "Encoding/KnownMachines.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<OutsideUse>
{
  static constexpr OutsideUse VALUE = OutsideUse::System;
};

template <> struct LastNumber<LookUpPromise>
{
  static constexpr LookUpPromise VALUE = LookUpPromise::FindsOrCloses;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OutsideMachine>& _machine) noexcept
{
  Describe(_archive, _machine.keys);
  DescribeAddress(_archive, _machine.address);
  _archive.Enumerated(_machine.use);
  DescribeName(_archive, _machine.interfaceHash);
  DescribeRegion(_archive, _machine.statedRegion);
  _archive.Flag(_machine.honorsIntentKey);
  _archive.Enumerated(_machine.lookUp);
  // What is only sent data has no intents to promise anything about.
  _archive.Require(_machine.use == OutsideUse::System || (!_machine.honorsIntentKey && _machine.lookUp == LookUpPromise::None),
                   EncodingFault::Contradiction);
}

} // namespace Neuron::Encoding
