#pragma once
#include <cstdint>

// What the log's printf formats share. Pure: no Windows, its users' tests run on Linux too.
namespace zanzo {

// A count or an address as printf's %llu and %llx take it: uint64_t, size_t and uintptr_t are unsigned long on Linux,
// unsigned long long on Windows.
constexpr unsigned long long Ull(uint64_t v) { return v; }

}  // namespace zanzo
