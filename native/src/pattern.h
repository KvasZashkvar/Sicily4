#pragma once

#include <cstdint>

namespace s4 {

struct ModuleRange {
    uintptr_t base = 0;
    size_t size = 0;
};

ModuleRange GetMainModuleRange();

struct ScanResult {
    uintptr_t addr = 0;

    explicit operator bool() const { return addr != 0; }

    ScanResult Add(int32_t offset) const {
        return addr ? ScanResult{addr + offset} : ScanResult{0};
    }

    // Resolves RIP-relative 32-bit displacement at (addr + dispOffset).
    ScanResult RipRef(int32_t dispOffset = 0) const {
        if (!addr) return {0};
        int32_t disp = *reinterpret_cast<const int32_t*>(addr + dispOffset);
        return {addr + dispOffset + 4 + disp};
    }

    // Resolves E8 rel32 call target.
    ScanResult CallTarget() const {
        return RipRef(1);
    }

    template <typename T>
    T As() const {
        return reinterpret_cast<T>(addr);
    }
};

// Scans the main executable image for an IDA-style byte pattern (e.g. "48 89 05 ? ? ? ? 80 78").
ScanResult PatternScan(const char* pattern, const char* name = nullptr);

} // namespace s4
