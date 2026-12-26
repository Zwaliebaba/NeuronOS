// Tools/OutsideMock/SampleJob.h
//
// A component for tests to send to a mock machine, as the assembler's text.
#pragma once

#include <cstdint>
#include <string_view>

namespace Neuron::OutsideMock
{

/// Add gives the sum of two numbers. Ask hands a number to the machine it runs on, and gives what that answers. Tell
/// returns an outcome and a detail that it is given.
inline constexpr std::string_view JOB_TEXT = R"pasm(
.version 1
.memory 1024
.frames 32
.callarea 64
.interface Model splittable import
  .operation Ask write
    .param value u64
    .result value u64
.end
.interface Job fused export
  .operation Add write
    .param value u64
    .param value u64
    .result value u64
    .export Add
  .operation Ask write
    .param value u64
    .result value u64
    .export Ask
  .operation Tell write
    .param value u64
    .export Tell
.end
.function Add returns params 4 slots 6
    add64   s4, s1, s2
    st64    s4, s3, 0
    const32 s5, 1
    ret     s5
.end
.function Ask returns params 3 slots 8
    const32 s4, 1
    const32 s5, 1000000000
    mov     s6, s1
    mov     s7, s2
    calli   s3, Model.Ask
    ret     s3
.end
.function Tell returns params 2 slots 2
    ret     s1
.end
)pasm";

inline constexpr std::uint32_t ADD = 0;
inline constexpr std::uint32_t ASK = 1;
inline constexpr std::uint32_t TELL = 2;

} // namespace Neuron::OutsideMock
