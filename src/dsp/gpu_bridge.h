// gpu_bridge.h — GPU 卷积的动态加载桥接
//
// 设计：管线【不】在链接期依赖 HIP。运行时尝试加载 rtagpu.dll：
//   * 找不到 DLL  ⟹ 返回不可用，管线自动退回 CPU 卷积（普通构建照常工作）
//   * 找到但 kernel 跑不起来（如架构不匹配）⟹ rta_gpu_available() 返回 0，同样退回
// 这样 GPU 是纯粹的"锦上添花"，不会让整个项目变得必须有显卡才能跑。
//
// ─────────────────────────────────────────────────────────────────────────────
// ★ 2026-10-27（261026-08）：DLL 新增**流式会话**接口，修掉"逐块调用丢 IR 拖尾"的缺陷
//
// 缺陷回顾（主线探针 tools/gpu_stream_verify.cpp 实测）：旧的 rta_gpu_convolve 是
// **无状态**的整块接口——每次调用从零做 OLA、只写 out[0..n)。管线每块只喂 4096 样，
// 于是"上一块对本块的 IR 拖尾"无处可来 ⟹ 每个块边界断裂，误差能量大于信号本身
// （+1.7~+3.4 dB）。它不是音质劣化，是算法性错误。
//
// 新接口（HIP 与 CUDA 两份后端导出同名符号）：
//
//   void* rta_gpu_convolve_create(const double* ir, long long irLen, int block);
//     · 建会话。成功返回不透明句柄；失败（无卡/显存不足/kernel 不可执行）返回 nullptr，
//       调用方应退回 CPU，**不得**当成致命错误。
//     · device 侧常驻：IR 的 P=ceil(irLen/block) 个分区谱 + irLen−1 个历史输入的谱
//       环形缓冲 + 累加缓冲；host 侧常驻：输入 FIFO（不足一块的余量）、输出 FIFO、
//       OLA 尾巴（block 个）。
//     · block 必须与 CPU StreamingConvolver 的 block 相同（非 2 的幂时按 1024 处理）。
//     · **延迟语义：latency() == block**，与 CPU StreamingConvolver 完全一致
//       （创建时输出 FIFO 预置 block 个零）。
//
//   int rta_gpu_convolve_stream(void* h, const double* in, long long n, double* out);
//     · in/out 都是 n 个样本（n 可任意切分：4096 一块、37 一样本都行），跨调用累计。
//     · 返回 0 成功；非 0 = 该次处理失败（设备丢失等），调用方应退回 CPU。
//     · 与 CPU StreamingConvolver::process **逐位等价**（同一 FIFO 逻辑、同一 double
//       乘累加、显式禁用 FMA 收缩），实测 max|Δ| = 0（见 tests/test_gpu_stream.cpp）。
//
//   void rta_gpu_convolve_destroy(void* h);
//     · 释放会话；nullptr 安全。
//
// 兼容性：老 DLL（没有这三个符号）⟹ stream_supported() == false，GpuStreamConvolver
// 自动退回 CPU StreamingConvolver —— 不崩、不改变输出。整块接口 rta_gpu_convolve
// 的契约完全不变（离线/批处理仍在用）。
// ─────────────────────────────────────────────────────────────────────────────
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "convolution.h"       // StreamingConvolver —— 流式桥的 CPU 回退路径
#include "gpu_backend.h"


namespace rta::dsp {

class GpuBridge {
public:
    static GpuBridge& instance() { static GpuBridge b; return b; }

    // For callers that explicitly need whole-block GPU convolution.
    bool available() const { return gpu_detail::find_gpu_backend("rta_gpu_convolve") != nullptr; }
    std::string status() const { return gpu_status_snapshot().status; }

    int convolve(const double* in, size_t n, const double* ir, size_t irLen,
                 double* out, int block) const {
        const auto* backend = gpu_detail::find_gpu_backend("rta_gpu_convolve");
        if (!backend) return -1;
        using ConvFn = int (*)(const double*, long long, const double*, long long, double*, int);
        const auto fn = reinterpret_cast<ConvFn>(backend->symbol("rta_gpu_convolve"));
        return fn(in, (long long)n, ir, (long long)irLen, out, block);
    }

    struct StreamExports {
        void* (*create)(const double*, long long, int) = nullptr;
        int (*process)(void*, const double*, long long, double*) = nullptr;
        void (*destroy)(void*) = nullptr;
    };

    StreamExports stream_exports(GpuVendor vendor = gpu_vendor_choice()) const {
        for (const char* name : gpu_dll_candidates(vendor)) {
            auto& backend = gpu_detail::gpu_backend(name);
            if (!backend.ensure_probed()) continue;
            StreamExports s;
            s.create = reinterpret_cast<decltype(s.create)>(backend.symbol("rta_gpu_convolve_create"));
            s.process = reinterpret_cast<decltype(s.process)>(backend.symbol("rta_gpu_convolve_stream"));
            s.destroy = reinterpret_cast<decltype(s.destroy)>(backend.symbol("rta_gpu_convolve_destroy"));
            if (s.create && s.process && s.destroy) return s;
        }
        return {};
    }

    bool stream_supported() const { return stream_exports().create != nullptr; }
private:
    GpuBridge() = default;
};

// ---------------------------------------------------------------------------
// GpuStreamConvolver —— 管线直接用的流式卷积器（GPU 优先，自动退回 CPU）
//
// 契约与 StreamingConvolver 完全一致：
//   * construct(ir, block) → latency() == block
//   * process(in, out, n) 任意分块，跨调用保持状态
//   * reset(ir) 换 IR
// 与 CPU 版**逐位等价**（GPU 路径只把乘累加搬到显卡，FFT/IFFT 与 FIFO 逻辑同一份实现）。
// 降级策略：
//   * DLL 缺失 / 老 DLL 没有流式符号 / create 失败 ⟹ 直接走 CPU StreamingConvolver
//   * 运行中 stream_process 返回非 0（设备丢失）⟹ **永久**降级到 CPU，并用同一份 IR
//     重建（会出现一次 block 帧的重新预置延迟，但不崩、不静默出错）
// ---------------------------------------------------------------------------
class GpuStreamConvolver {
public:
    explicit GpuStreamConvolver(const std::vector<double>& ir, size_t block = 1024,
                               GpuVendor vendor = gpu_vendor_choice())
        : vendor_(vendor), ir_(ir), B_(norm_block(block)) {
        open_gpu_or_cpu();
    }
    ~GpuStreamConvolver() { close(); }
    GpuStreamConvolver(const GpuStreamConvolver&) = delete;
    GpuStreamConvolver& operator=(const GpuStreamConvolver&) = delete;

    size_t latency() const { return B_; }        // 与 CPU StreamingConvolver 相同：= block
    size_t block_size() const { return B_; }
    bool on_gpu() const { return h_ != nullptr; }        // 当前是否真的走显卡
    std::string status() const { return gpu_status_snapshot(vendor_).status; }

    void reset(const std::vector<double>& ir) {
        ir_ = ir;
        close();
        open_gpu_or_cpu();
    }

    void process(const double* in, double* out, size_t n) {
        if (h_) {
            if (gpu_.process(h_, in, (long long)n, out) == 0) return;
            // 设备丢失等：永久降级到 CPU（同一份 IR 重建一份流式卷积器）
            close_gpu();
            cpu_.reset(new StreamingConvolver(ir_, B_));
        }
        if (cpu_) cpu_->process(in, out, n);
        else for (size_t i = 0; i < n; ++i) out[i] = 0.0;
    }

private:
    static size_t norm_block(size_t b) { return (b == 0 || (b & (b - 1)) != 0) ? size_t(1024) : b; }
    void open_gpu_or_cpu() {
        gpu_ = GpuBridge::instance().stream_exports(vendor_);
        if (gpu_.create && !ir_.empty())
            h_ = gpu_.create(ir_.data(), (long long)ir_.size(), (int)B_);
        if (!h_) cpu_.reset(new StreamingConvolver(ir_, B_));
    }
    void close_gpu() {
        if (h_) { gpu_.destroy(h_); h_ = nullptr; }
    }
    void close() { close_gpu(); cpu_.reset(); }

    GpuVendor vendor_;
    GpuBridge::StreamExports gpu_;
    std::vector<double> ir_;
    size_t B_ = 1024;
    void* h_ = nullptr;
    std::unique_ptr<StreamingConvolver> cpu_;
};

} // namespace rta::dsp
