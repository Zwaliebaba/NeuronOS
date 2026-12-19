// CoreLibrary/Machine.h
//
// The one place NeuronCore states the machine it assumes (AGENTS.md §3): 64-bit and little-endian. Everything else
// relies on both and asserts neither again. Use the fixed-width types rather than assuming the size of `long`.
#pragma once

#include <bit>

static_assert(sizeof(void*) == 8, "NeuronCore assumes a 64-bit machine (AGENTS.md section 3)");
static_assert(std::endian::native == std::endian::little, "NeuronCore assumes a little-endian machine (AGENTS.md section 3)");
