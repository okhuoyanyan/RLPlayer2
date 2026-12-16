// Private backend for test_gpu_startup.py. Handles only the test's silent audio.
#include <algorithm>
#include <windows.h>

namespace {
HMODULE module;

void record(const char* event, DWORD length) {
    wchar_t path[MAX_PATH];
    const DWORD size = GetModuleFileNameW(module, path, MAX_PATH);
    if (size == 0 || size + 7 >= MAX_PATH) return;
    const wchar_t extension[] = L".events";
    for (DWORD i = 0; i < ARRAYSIZE(extension); ++i) path[size + i] = extension[i];
    const HANDLE file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written;
    WriteFile(file, event, length, &written, nullptr);
    CloseHandle(file);
}
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        module = instance;
        record("load\n", 5);
    }
    return TRUE;
}

extern "C" __declspec(dllexport) int rta_gpu_available() {
    record("probe\n", 6);
    wchar_t outcome[2];
    if (GetEnvironmentVariableW(L"RTA_TEST_GPU_OUTCOME", outcome, 2) != 1) return 0;
    if (outcome[0] == L'e') {
        // Private continuable application exception, with no invalid memory operation.
        record("exception\n", 10);
        RaiseException(0xE0524C50, 0, 0, nullptr);
        return 0;
    }
    return outcome[0] == L'1';
}

extern "C" __declspec(dllexport) int rta_gpu_convolve(const double*, long long frames,
                                                      const double*, long long, double* out, int) {
    std::fill_n(out, frames, 0.0);
    return 0;
}

extern "C" __declspec(dllexport) void rta_gpu_resample_invalidate() {}

extern "C" __declspec(dllexport) int rta_gpu_resample(const double*, int channels, long long,
                                                      const double*, int, int, const int*, const int*,
                                                      long long frames, double* out) {
    record("resample\n", 9);
    std::fill_n(out, frames * channels, 0.0);
    return static_cast<int>(frames);
}
