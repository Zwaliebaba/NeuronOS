// Fuzz/PrinterFuzz/PrinterFuzz.cpp
//
// The fuzz target of the printer of P-code (AGENTS.md §3, R27; ADR-005, ADR-022): libFuzzer hands Assembler::Print bytes
// it has made up. They end in a fault that has a name, or in a text no longer than the assembler reads. A component that
// the verifier accepts has one spelling, so its text assembles to the same bytes, and the only reason to have no text is
// that the text would be too long. The text of any other bytes is assembled as well: what comes of it is not promised,
// only that it is a component or an error. Anything else stops the process, and libFuzzer keeps the input that did it.
#include "pch.h"
#include "Runtime/Component.h"
#include "Tools/Assembler/Assembler.h"
#include "Tools/Assembler/Printer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace Neuron::PrinterFuzz
{
namespace
{

/// Stops the process when a promise does not hold: libFuzzer reports it and keeps the input.
void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

} // namespace
} // namespace Neuron::PrinterFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  namespace Assembler = Neuron::Assembler;
  using Neuron::PrinterFuzz::Require;
  const std::span<const std::uint8_t> bytes(_data, _size);
  const bool isComponent = Neuron::Runtime::Component::Verify(bytes).has_value();
  const auto text = Assembler::Print(bytes);
  if (!text.has_value())
  {
    Require(text.error() != Assembler::PrintFault::None);
    Require(!Assembler::Describe(text.error()).empty());
    Require(!isComponent || text.error() == Assembler::PrintFault::TooLarge);
    return 0;
  }
  Require(text->size() <= Assembler::ASSEMBLER_TEXT_BYTES_MAX);
  const auto assembled = Assembler::Assemble(*text);
  if (isComponent)
  {
    Require(assembled.has_value());
    Require(std::ranges::equal(*assembled, bytes));
  }
  return 0;
}
