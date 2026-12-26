// Encoding/AgentLayouts.h
//
// The layout of an agent's scope, which its delegation and the request for one share. Like Encoding/Layout.h, this
// header is for the .cpp files of Encoding.
#pragma once

#include "Encoding/AgentDelegation.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AgentScope>& _scope) noexcept
{
  DescribeNames(_archive, _scope.runsOn, 1, AGENT_DEVICES_MAX);
  Crypto::Hash256 previous{};
  _archive.List(_scope.grants, 1, AGENT_GRANTS_MAX,
                [&_archive, &previous](auto& _grant)
                {
                  DescribeName(_archive, _grant.object);
                  _archive.U32(_grant.rights);
                  _archive.Require(_grant.rights != 0 && (_grant.rights & ~RIGHTS_ALL) == 0, EncodingFault::UnknownNumber);
                  _archive.Require(previous < _grant.object, EncodingFault::NotInOrder);
                  previous = _grant.object;
                });
  _archive.U64(_scope.budget.costMicrocentsMax);
  _archive.U64(_scope.budget.callsMax);
  DescribeTime(_archive, _scope.untilNanoseconds);
}

} // namespace Neuron::Encoding
