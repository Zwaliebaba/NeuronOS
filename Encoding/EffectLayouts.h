// Encoding/EffectLayouts.h
//
// What the records about effects have in common: the journal's (Encoding/Effect.h) and the audit log's
// (Encoding/AuditBatch.h). Like Encoding/Layout.h, this header is for the .cpp files of Encoding.
#pragma once

#include "Encoding/Effect.h"
#include "Encoding/Layout.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<EffectKind>
{
  static constexpr EffectKind VALUE = EffectKind::Payment;
};

template <> struct LastNumber<JournalStep>
{
  static constexpr JournalStep VALUE = JournalStep::Ended;
};

} // namespace Neuron::Encoding
