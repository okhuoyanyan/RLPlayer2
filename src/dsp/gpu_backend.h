#pragma once
#include <mutex>
#include "gpu_pref.h"
#include "platform/dynlib.h"

namespace rta::dsp {

enum class GpuProbeState { Unprobed, Probing, Available, Unavailable, Fault, Disabled };

inline const char* gpu_probe_state_name(GpuProbeState state) {
    switch (state) {
    case GpuProbeState::Probing: return "probing";
    case GpuProbeState::Available: return "available";
    case GpuProbeState::Unavailable:
    case GpuProbeState::Fault: return "unavailable";
    case GpuProbeState::Disabled: return "disabled";
    default: return "unprobed";
    }
}

namespace gpu_detail {

// In-process recovery for driver exceptions that can be handled by Windows SEH.
// Keep these wrappers free of local objects requiring C++ unwinding (MSVC C2712).
inline int open_guarded(rta::platform::SharedLib& lib, const char* name) {
#if defined(_MSC_VER)
    __try { return lib.open(name) ? 1 : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
#else
    return lib.open(name) ? 1 : 0;
#endif
}

inline int probe_avail_guarded(int (*fn)()) {
#if defined(_MSC_VER)
    __try { return fn(); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
#else
    return fn();
#endif
}

inline void close_guarded(rta::platform::SharedLib& lib) {
#if defined(_MSC_VER)
    __try { lib.close(); }
    __except (EXCEPTION_EXECUTE_HANDLER) { lib.detach(); }
#else
    lib.close();
#endif
}

// Serialize the first probe of each DLL, then publish the immutable result.
// Readers of status never enter call_once or wait for the driver.
class GpuBackend {
public:
    explicit GpuBackend(const char* name) : name_(name) {}
    ~GpuBackend() { lib_.detach(); } // Let the OS unload process-lifetime backends.

    GpuProbeState state() const { return state_.load(std::memory_order_acquire); }

    bool ensure_probed() {
        std::call_once(probeOnce_, [this] {
            state_.store(GpuProbeState::Probing, std::memory_order_release);
            const int opened = open_guarded(lib_, name_);
            const auto fn = opened == 1
                ? reinterpret_cast<int (*)()>(lib_.symbol("rta_gpu_available")) : nullptr;
            const int probe = opened == 1 ? (fn ? probe_avail_guarded(fn) : 0) : opened;
            // Successful backends stay loaded for the entire process. Existing sessions
            // hold their original exports even when the user changes the preference.
            // After a fault, don't execute DLL detach code or try that backend again.
            if (probe < 0) lib_.detach();
            if (probe >= 0 && probe != 1) close_guarded(lib_);
            state_.store(probe == 1 ? GpuProbeState::Available :
                         probe < 0 ? GpuProbeState::Fault : GpuProbeState::Unavailable,
                         std::memory_order_release);
        });
        return state() == GpuProbeState::Available;
    }

    void* symbol(const char* name) const { return lib_.symbol(name); }

private:
    const char* name_;
    std::once_flag probeOnce_;
    std::atomic<GpuProbeState> state_{GpuProbeState::Unprobed};
    rta::platform::SharedLib lib_;
};

inline GpuBackend& gpu_backend(const char* name) {
    static GpuBackend hip(kHipGpuDll), dx12(kDx12GpuDll), cuda(kCudaGpuDll);
    if (name == kHipGpuDll) return hip;
    if (name == kDx12GpuDll) return dx12;
    return cuda;
}

// Look for the requested capability in preference order. A working backend
// can lack a particular export, so keep considering the later candidates.
inline GpuBackend* find_gpu_backend(const char* exportName, GpuVendor vendor = gpu_vendor_choice()) {
    for (const char* name : gpu_dll_candidates(vendor)) {
        auto& backend = gpu_backend(name);
        if (backend.ensure_probed() && backend.symbol(exportName)) return &backend;
    }
    return nullptr;
}

} // namespace gpu_detail

struct GpuStatusSnapshot {
    GpuVendor vendor;
    GpuProbeState state;
    GpuProbeState cudaState;
    std::string status;

    bool available() const { return state == GpuProbeState::Available; }
};

inline GpuStatusSnapshot gpu_status_snapshot(GpuVendor vendor = gpu_vendor_choice()) {
    if (vendor == GpuVendor::Off)
        return {vendor, GpuProbeState::Disabled, GpuProbeState::Disabled, "GPU 已关闭（使用 CPU）"};

    const auto cuda = gpu_detail::gpu_backend(kCudaGpuDll).state();
    bool pending = false;
    bool probing = false;
    std::string tried;
    for (const char* name : gpu_dll_candidates(vendor)) {
        const auto state = gpu_detail::gpu_backend(name).state();
        if (state == GpuProbeState::Available)
            return {vendor, state, cuda, std::string("GPU 可用（") + name + "）"};
        pending |= state == GpuProbeState::Unprobed;
        probing |= state == GpuProbeState::Probing;
        if (!tried.empty()) tried += " / ";
        tried += name;
        if (state == GpuProbeState::Fault) tried += "（探测异常）";
    }
    if (probing) return {vendor, GpuProbeState::Probing, cuda, "正在检测 GPU"};
    if (pending) return {vendor, GpuProbeState::Unprobed, cuda, "GPU 尚未检测（使用时检测）"};
    return {vendor, GpuProbeState::Unavailable, cuda, "未找到可执行的 GPU 后端（" + tried + "），使用 CPU"};
}

} // namespace rta::dsp
