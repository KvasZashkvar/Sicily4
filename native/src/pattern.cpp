#include "pattern.h"
#include "log.h"

#include <windows.h>
#include <cstdlib>
#include <cstring>

namespace s4 {

ModuleRange GetMainModuleRange() {
    static ModuleRange cached{};
    if (cached.base != 0) return cached;

    HMODULE mod = GetModuleHandleW(nullptr);
    if (!mod) return {};

    auto base = reinterpret_cast<uintptr_t>(mod);
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return {};

    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return {};

    cached.base = base;
    cached.size = nt->OptionalHeader.SizeOfImage;
    return cached;
}

ScanResult PatternScan(const char* pattern, const char* name) {
    ModuleRange mod = GetMainModuleRange();
    if (!mod.base || !mod.size || !pattern) return {0};

    int16_t bytes[256];
    size_t len = 0;

    const char* p = pattern;
    while (*p && len < 256) {
        while (*p == ' ' || *p == '\t') ++p;
        if (!*p) break;
        if (*p == '?') {
            bytes[len++] = -1;
            ++p;
            if (*p == '?') ++p;
        } else {
            char* end = nullptr;
            unsigned long val = std::strtoul(p, &end, 16);
            if (end == p) break;
            bytes[len++] = static_cast<int16_t>(val & 0xFF);
            p = end;
        }
    }

    if (len == 0 || len > mod.size) return {0};

    const auto* mem = reinterpret_cast<const uint8_t*>(mod.base);
    const size_t limit = mod.size - len;
    const size_t half = (len + 1) / 2;

    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < half; ++j) {
            int16_t l = bytes[j];
            if (l != -1 && mem[i + j] != static_cast<uint8_t>(l)) {
                match = false;
                break;
            }
            int16_t r = bytes[len - 1 - j];
            if (r != -1 && mem[i + len - 1 - j] != static_cast<uint8_t>(r)) {
                match = false;
                break;
            }
        }
        if (match) {
            uintptr_t found = mod.base + i;
            if (name) {
                Log("pattern OK   %-24s = 0x%llX (RVA 0x%llX)",
                    name,
                    static_cast<unsigned long long>(found),
                    static_cast<unsigned long long>(i));
            }
            return {found};
        }
    }

    if (name) {
        Log("pattern MISS %-24s (%s)", name, pattern);
    }
    return {0};
}

} // namespace s4
