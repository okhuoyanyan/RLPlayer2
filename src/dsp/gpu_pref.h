// gpu_pref.h — GPU 后端偏好（AMD / NVIDIA / 自动 / 关闭）
//
// 为什么需要它：AMD 走 HIP（rtagpu.dll），NVIDIA 需要 CUDA 版后端（rtagpu_cuda.dll）。
// 两者的导出符号完全一样，所以"选哪张卡"只需要换加载的 DLL 名字。
// 注意：选了一个没有对应后端的厂商，不会报错崩掉，而是如实退回 CPU 并在信号链里写清楚。
#pragma once
#include <atomic>
#include <string>
#include <vector>

namespace rta::dsp {

enum class GpuVendor { Auto, Amd, Nvidia, Off };

inline GpuVendor parse_gpu_vendor(const std::string& v) {
    if (v == "amd") return GpuVendor::Amd;
    if (v == "nvidia" || v == "cuda") return GpuVendor::Nvidia;
    if (v == "off") return GpuVendor::Off;
    return GpuVendor::Auto;
}

inline std::atomic<GpuVendor>& gpu_vendor_preference() {
    static std::atomic<GpuVendor> v{GpuVendor::Auto};
    return v;
}
inline void set_gpu_vendor(const std::string& v) {
    gpu_vendor_preference().store(parse_gpu_vendor(v));
}
inline GpuVendor gpu_vendor_choice() { return gpu_vendor_preference().load(); }

inline const char* gpu_vendor_name(GpuVendor v) {
    switch (v) {
    case GpuVendor::Amd: return "amd";
    case GpuVendor::Nvidia: return "nvidia";
    case GpuVendor::Off: return "off";
    default: return "auto";
    }
}
inline const char* gpu_vendor() { return gpu_vendor_name(gpu_vendor_choice()); }

inline constexpr char kHipGpuDll[] = "rtagpu.dll";
inline constexpr char kDx12GpuDll[] = "rtagpu_dx12.dll";
inline constexpr char kCudaGpuDll[] = "rtagpu_cuda.dll";

// 按调用者取到的偏好快照列出候选，避免一次读取混用两个设置。
inline std::vector<const char*> gpu_dll_candidates(GpuVendor v = gpu_vendor_choice()) {
    if (v == GpuVendor::Off) return {};
    // 顺序：HIP（AMD）→ D3D12（AMD/NVIDIA/Intel 通用）→ CUDA（可选）
    if (v == GpuVendor::Amd) return { kHipGpuDll, kDx12GpuDll };
    if (v == GpuVendor::Nvidia) return { kCudaGpuDll, kDx12GpuDll };
    return { kHipGpuDll, kDx12GpuDll, kCudaGpuDll };
}

} // namespace rta::dsp
