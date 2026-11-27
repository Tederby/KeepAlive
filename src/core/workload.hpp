#pragma once

#include "core/config.hpp"

#include <cstdint>

namespace keepalive::core {

// Executes one short, register-bound scalar integer ALU batch to keep the
// current logical core in C0 without emitting AVX/AVX2/FMA or memory traffic.
void RunWorkloadBatch(uint64_t& state, WorkloadMode mode) noexcept;

} // namespace keepalive::core
