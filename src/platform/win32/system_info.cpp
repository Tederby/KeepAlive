#include "platform/win32/system_info.hpp"

#include <windows.h>

#if defined(__GNUC__) || defined(__clang__)
#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#endif
#elif defined(_MSC_VER)
#include <intrin.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <string_view>
#include <vector>

namespace keepalive::platform::win32 {

namespace {

std::string QueryCpuBrandRaw() {
#if (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    if (__get_cpuid(0x80000000U, &eax, &ebx, &ecx, &edx) == 0 || eax < 0x80000004U) {
        return "Unknown CPU";
    }
    char brand[49] = {};
    for (unsigned int i = 0; i < 3; ++i) {
        __get_cpuid(0x80000002U + i, &eax, &ebx, &ecx, &edx);
        std::memcpy(brand + i * 16 + 0, &eax, 4);
        std::memcpy(brand + i * 16 + 4, &ebx, 4);
        std::memcpy(brand + i * 16 + 8, &ecx, 4);
        std::memcpy(brand + i * 16 + 12, &edx, 4);
    }
    brand[48] = '\0';
    return std::string(brand);
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int regs[4] = {};
    __cpuid(regs, static_cast<int>(0x80000000U));
    if (static_cast<unsigned int>(regs[0]) < 0x80000004U) {
        return "Unknown CPU";
    }
    char brand[49] = {};
    for (int i = 0; i < 3; ++i) {
        __cpuid(regs, static_cast<int>(0x80000002U) + i);
        std::memcpy(brand + i * 16, regs, 16);
    }
    brand[48] = '\0';
    return std::string(brand);
#else
    return "Unknown CPU";
#endif
}

std::string ToUpperAscii(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'a' && c <= 'z') {
            c = static_cast<char>(c - 'a' + 'A');
        }
    }
    return out;
}

void EraseAllCaseSensitive(std::string& s, std::string_view token) {
    if (token.empty()) {
        return;
    }
    size_t pos = 0;
    while ((pos = s.find(token, pos)) != std::string::npos) {
        s.erase(pos, token.size());
    }
}

std::string CollapseAndTrimSpaces(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    bool prev_space = true;
    for (char c : input) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!prev_space) {
                out.push_back(' ');
                prev_space = true;
            }
        } else {
            out.push_back(c);
            prev_space = false;
        }
    }
    if (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

std::string FormatShortCpuBrand(std::string_view raw) {
    std::string s = ToUpperAscii(raw);

    // Strip common marketing suffixes so the real SKU fits cleanly in telemetry headers.
    const std::array<std::string_view, 8> kNoise = {
        "(R)",
        "(TM)",
        " WITH RADEON VEGA MOBILE GFX",
        " WITH RADEON GRAPHICS",
        " RADEON GRAPHICS",
        " MOBILE PROCESSOR",
        " PROCESSOR",
        " CPU"
    };
    for (std::string_view token : kNoise) {
        EraseAllCaseSensitive(s, token);
    }

    // Remove trailing "@ X.XXGHZ" clock suffix if present.
    const size_t at_pos = s.find(" @ ");
    if (at_pos != std::string::npos) {
        s.resize(at_pos);
    }

    s = CollapseAndTrimSpaces(s);
    if (s.empty()) {
        return "UNKNOWN CPU";
    }
    if (s.size() > 26) {
        s.resize(26);
        while (!s.empty() && s.back() == ' ') {
            s.pop_back();
        }
    }
    return s;
}

uint32_t QueryPhysicalCoreCount() {
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
    if (len == 0 || GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        return 0;
    }

    std::vector<BYTE> buf(len);
    if (!GetLogicalProcessorInformationEx(
            RelationProcessorCore,
            reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()),
            &len)) {
        return 0;
    }

    uint32_t count = 0;
    DWORD offset = 0;
    while (offset < len) {
        const auto* info = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data() + offset);
        if (info->Size == 0) {
            break;
        }
        if (info->Relationship == RelationProcessorCore) {
            ++count;
        }
        offset += info->Size;
    }
    return count;
}

} // namespace

HostSystemInfo QueryHostSystemInfo() {
    HostSystemInfo info{};
    info.cpu_brand_raw = CollapseAndTrimSpaces(QueryCpuBrandRaw());
    info.cpu_brand_short = FormatShortCpuBrand(info.cpu_brand_raw);

    DWORD logical = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (logical == 0) {
        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        logical = si.dwNumberOfProcessors > 0 ? si.dwNumberOfProcessors : 1;
    }
    info.logical_threads = static_cast<uint32_t>(logical);

    const uint32_t phys = QueryPhysicalCoreCount();
    info.physical_cores = (phys > 0) ? phys : info.logical_threads;
    info.process_id = static_cast<uint32_t>(GetCurrentProcessId());
    return info;
}

} // namespace keepalive::platform::win32
