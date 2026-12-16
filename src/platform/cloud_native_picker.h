// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <shobjidl.h>
#include <filesystem>
#include <mutex>
#include <thread>

namespace rta::platform::cloud_native_picker {
struct Result {
    std::filesystem::path path;
    bool cancelled = false;
};

inline Result pick(bool directory) {
    static std::mutex dialogMutex;
    std::unique_lock<std::mutex> onlyOne(dialogMutex, std::try_to_lock);
    if (!onlyOne) return {};
    Result result;
    std::thread shell([&] {
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return;
        IFileOpenDialog* dialog = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&dialog)))) {
            FILEOPENDIALOGOPTIONS options{};
            if (SUCCEEDED(dialog->GetOptions(&options)) &&
                SUCCEEDED(dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                    FOS_DONTADDTORECENT | (directory ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST)))) {
                dialog->SetTitle(directory ? L"选择要关联的网盘下载或同步目录" : L"选择已下载的网盘音频");
                const auto shown = dialog->Show(nullptr);
                result.cancelled = shown == HRESULT_FROM_WIN32(ERROR_CANCELLED);
                IShellItem* item = nullptr;
                if (SUCCEEDED(shown) && SUCCEEDED(dialog->GetResult(&item))) {
                    PWSTR path = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) result.path = path;
                    CoTaskMemFree(path);
                    item->Release();
                }
            }
            dialog->Release();
        }
        CoUninitialize();
    });
    shell.join();
    return result;
}
} // namespace rta::platform::cloud_native_picker
