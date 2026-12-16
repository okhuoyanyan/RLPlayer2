// cpu_topology.h — 物理核 / SMT / 逻辑 CPU 拓扑（Windows，用户态只读）
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace rta::platform {

struct CoreInfo {
    int index = 0;
    int efficiency = 0;
    uint64_t mask = 0;
    std::vector<int> logical;
};

inline int logical_cpu_count() {
    const DWORD n = GetActiveProcessorCount(0);
    return n == 0 ? 1 : (int)n;
}

inline uint64_t all_cpu_mask() {
    const int n = logical_cpu_count();
    if (n >= 64) return ~0ull;
    return (n <= 0) ? 1ull : ((1ull << n) - 1ull);
}

inline std::string mask_hex(uint64_t mask) {
    std::ostringstream o;
    o << "0x" << std::hex << std::uppercase << mask;
    return o.str();
}

inline int first_cpu(uint64_t mask) {
    for (int i = 0; i < 64; ++i)
        if (mask & (1ull << i)) return i;
    return -1;
}

inline bool mask_has(uint64_t mask, int cpu) {
    return cpu >= 0 && cpu < 64 && (mask & (1ull << cpu)) != 0;
}

// 只解析 processor group 0；本机 8C/16T 单组。>64 逻辑处理器的机器会退化为
// 第一组，UI 会明确显示“仅组 0”，不假装支持跨组独占。
inline std::vector<CoreInfo> physical_cores() {
    std::vector<CoreInfo> out;
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
    if (len == 0) return out;
    std::vector<unsigned char> buf(len, 0);
    if (!GetLogicalProcessorInformationEx(RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf.data(), &len))
        return out;
    size_t off = 0;
    int idx = 0;
    while (off + 8 <= len) {
        const auto* p = (const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*)(buf.data() + off);
        if (p->Relationship == RelationProcessorCore && p->Size >= 32) {
            CoreInfo c;
            c.index = idx++;
            c.efficiency = (int)p->Processor.EfficiencyClass;
            const WORD groups = p->Processor.GroupCount;
            for (WORD g = 0; g < groups; ++g) {
                const GROUP_AFFINITY& ga = p->Processor.GroupMask[g];
                if (ga.Group != 0) continue;
                c.mask |= (uint64_t)ga.Mask;
            }
            for (int cpu = 0; cpu < 64; ++cpu)
                if (c.mask & (1ull << cpu)) c.logical.push_back(cpu);
            if (c.mask) out.push_back(c);
        }
        if (p->Size == 0) break;
        off += p->Size;
    }
    return out;
}

inline std::vector<int> logical_cpus_for_mask(uint64_t mask) {
    std::vector<int> v;
    for (int i = 0; i < 64; ++i)
        if (mask & (1ull << i)) v.push_back(i);
    return v;
}

} // namespace rta::platform