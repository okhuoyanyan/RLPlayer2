#pragma once
// Bounded Windows Imaging Component encoding for paired remote image payloads.
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <wincodec.h>
#include <wrl/client.h>

namespace rta::net::mobile_image {
inline constexpr size_t max_original = 2 * 1024 * 1024;
inline constexpr size_t max_source = 24 * 1024 * 1024;
inline constexpr UINT thumbnail_edge = 1024;

inline std::string_view mime(std::string_view data) {
    const auto byte = [&](size_t index) { return static_cast<unsigned char>(data[index]); };
    if (data.size() >= 3 && byte(0) == 0xff && byte(1) == 0xd8 && byte(2) == 0xff) return "image/jpeg";
    if (data.starts_with("\x89PNG\r\n\x1a\n")) return "image/png";
    if (data.size() >= 12 && data.starts_with("RIFF") && data.substr(8,4) == "WEBP") return "image/webp";
    if (data.starts_with("GIF87a") || data.starts_with("GIF89a")) return "image/gif";
    if (data.size() >= 14 && data.starts_with("BM")) return "image/bmp";
    return {};
}

struct ComScope {
    const HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComScope() { if (SUCCEEDED(result)) CoUninitialize(); }
    bool usable() const { return SUCCEEDED(result) || result == RPC_E_CHANGED_MODE; }
};

inline std::string thumbnail(std::string& input,UINT maxEdge=thumbnail_edge,UINT minEdge=1) {
    using Microsoft::WRL::ComPtr;
    if (input.empty() || input.size() > max_source) return {};
    ComScope com;
    if (!com.usable()) return {};
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    UINT width = 0, height = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))
        || FAILED(factory->CreateStream(&stream))
        || FAILED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(input.data()), static_cast<DWORD>(input.size())))
        || FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder))
        || FAILED(decoder->GetFrame(0, &frame))
        || FAILED(frame->GetSize(&width, &height))) return {};
    const auto edge = std::max<UINT>(width,height);
    if (std::min(width,height) < minEdge || edge > 16000 || uint64_t(width)*height > 40'000'000) return {};
    const UINT newWidth = edge <= maxEdge ? width : std::max<UINT>(1u,width*maxEdge/edge);
    const UINT newHeight = edge <= maxEdge ? height : std::max<UINT>(1u,height*maxEdge/edge);

    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> converter;
    ComPtr<IStream> destination;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> output;
    ComPtr<IPropertyBag2> properties;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    if (FAILED(factory->CreateBitmapScaler(&scaler))
        || FAILED(scaler->Initialize(frame.Get(), newWidth, newHeight, WICBitmapInterpolationModeFant))
        || FAILED(factory->CreateFormatConverter(&converter))
        || FAILED(converter->Initialize(scaler.Get(), format, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))
        || FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &destination))
        || FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder))
        || FAILED(encoder->Initialize(destination.Get(), WICBitmapEncoderNoCache))
        || FAILED(encoder->CreateNewFrame(&output, &properties))
        || FAILED(output->Initialize(properties.Get()))
        || FAILED(output->SetSize(newWidth, newHeight))
        || FAILED(output->SetPixelFormat(&format)) || !IsEqualGUID(format,GUID_WICPixelFormat24bppBGR)
        || FAILED(output->WriteSource(converter.Get(), nullptr))
        || FAILED(output->Commit()) || FAILED(encoder->Commit())) return {};
    STATSTG stats{};
    if (FAILED(destination->Stat(&stats, STATFLAG_NONAME)) || !stats.cbSize.QuadPart
        || stats.cbSize.QuadPart > max_original) return {};
    std::string bytes(static_cast<size_t>(stats.cbSize.QuadPart), '\0');
    ULONG read = 0;
    if (FAILED(destination->Seek({}, STREAM_SEEK_SET, nullptr))
        || FAILED(destination->Read(bytes.data(), static_cast<ULONG>(bytes.size()), &read))
        || read != bytes.size() || mime(bytes) != "image/jpeg") return {};
    return bytes;
}
}
