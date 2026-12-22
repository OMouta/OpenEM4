// Saves parts of the screen as JPEG files, with Windows' desktop duplication. run.ps1 photographs
// the game with it. The game's driver sends its frames past the desktop's own image, so that a
// plain copy of the screen (BitBlt, CopyFromScreen) keeps showing an old one.
//
//   deskshot <log.txt>
//
// It reads one line a picture from its input, "<left> <top> <width> <height> <file.jpg>" in the
// desktop's pixels, and ends with the input. What fails goes to the log.
//
// Build, in a Visual Studio x64 prompt at the repository's root:
//   cl /nologo /std:c++20 /EHsc /O2 /MT tools\probe\deskshot.cpp /Fo:build\tools\ /Fe:build\tools\deskshot.exe d3d11.lib dxgi.lib gdiplus.lib user32.lib ole32.lib
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <gdiplus.h>
#include <wrl/client.h>

#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

using Microsoft::WRL::ComPtr;

static void check(HRESULT result, const char* what) {
    if (SUCCEEDED(result)) return;
    char text[96];
    std::snprintf(text, sizeof text, "%s failed, 0x%08lx", what, static_cast<unsigned long>(result));
    throw std::runtime_error(text);
}

// The output that holds the middle of the rectangle.
static ComPtr<IDXGIOutput1> find_output(const RECT& rect, ComPtr<IDXGIAdapter1>& adapter, RECT& bounds) {
    ComPtr<IDXGIFactory1> factory;
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
    const POINT middle{(rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2};
    for (UINT a = 0; factory->EnumAdapters1(a, &adapter) == S_OK; a++) {
        ComPtr<IDXGIOutput> output;
        for (UINT o = 0; adapter->EnumOutputs(o, &output) == S_OK; o++) {
            DXGI_OUTPUT_DESC desc;
            check(output->GetDesc(&desc), "GetDesc");
            if (!PtInRect(&desc.DesktopCoordinates, middle)) continue;
            bounds = desc.DesktopCoordinates;
            ComPtr<IDXGIOutput1> found;
            check(output.As(&found), "IDXGIOutput1");
            return found;
        }
    }
    throw std::runtime_error("no screen holds the rectangle");
}

static void save(const RECT& rect, const std::wstring& path) {
    ComPtr<IDXGIAdapter1> adapter;
    RECT bounds;
    const auto output = find_output(rect, adapter, bounds);
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    check(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context), "D3D11CreateDevice");
    ComPtr<IDXGIOutputDuplication> duplication;
    check(output->DuplicateOutput(device.Get(), &duplication), "DuplicateOutput");

    // The first image is the desktop's own, which the game's frames went past. The third is new.
    ComPtr<ID3D11Texture2D> copy;
    D3D11_TEXTURE2D_DESC desc{};
    for (int tries = 0, images = 0; images < 3; tries++) {
        DXGI_OUTDUPL_FRAME_INFO info{};
        ComPtr<IDXGIResource> resource;
        const HRESULT result = duplication->AcquireNextFrame(200, &info, &resource);
        if (tries == 20 || result == DXGI_ERROR_WAIT_TIMEOUT && images > 0) break;  // Nothing moves on the screen.
        if (result == DXGI_ERROR_WAIT_TIMEOUT) continue;
        check(result, "AcquireNextFrame");
        if (info.LastPresentTime.QuadPart != 0) {
            ComPtr<ID3D11Texture2D> image;
            check(resource.As(&image), "ID3D11Texture2D");
            if (!copy) {
                image->GetDesc(&desc);
                if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM) throw std::runtime_error("the screen's format is not BGRA with 8 bits");
                desc.Usage = D3D11_USAGE_STAGING;
                desc.BindFlags = 0;
                desc.MiscFlags = 0;
                desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                check(device->CreateTexture2D(&desc, nullptr, &copy), "CreateTexture2D");
            }
            context->CopyResource(copy.Get(), image.Get());
            images++;
        }
        check(duplication->ReleaseFrame(), "ReleaseFrame");
    }
    if (!copy) throw std::runtime_error("the screen showed no new frame");
    D3D11_MAPPED_SUBRESOURCE mapped;
    check(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map");

    // In fullscreen the screen may have another size than the window claims.
    const RECT screen{0, 0, static_cast<LONG>(desc.Width), static_cast<LONG>(desc.Height)};
    RECT wanted = rect, part;
    OffsetRect(&wanted, -bounds.left, -bounds.top);
    if (!IntersectRect(&part, &wanted, &screen)) throw std::runtime_error("the rectangle is off the screen");
    auto* const first = static_cast<BYTE*>(mapped.pData) + part.top * static_cast<size_t>(mapped.RowPitch) + part.left * size_t{4};
    Gdiplus::Bitmap picture(part.right - part.left, part.bottom - part.top, static_cast<INT>(mapped.RowPitch), PixelFormat32bppRGB, first);
    const CLSID jpeg{0x557cf401, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    ULONG quality = 90;
    Gdiplus::EncoderParameters parameters;
    parameters.Count = 1;
    parameters.Parameter[0] = {Gdiplus::EncoderQuality, 1, Gdiplus::EncoderParameterValueTypeLong, &quality};
    const auto status = picture.Save(path.c_str(), &jpeg, &parameters);
    context->Unmap(copy.Get(), 0);
    if (status != Gdiplus::Ok) throw std::runtime_error("the picture could not be written");
}

int main(int count, char** arguments) {
    if (count != 2) {
        std::fputs("usage: deskshot <log.txt>\n", stderr);
        return 2;
    }
    std::ofstream log(arguments[1]);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token;
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) return 1;
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream words(line);
        long left, top, width, height;
        std::string path;
        if (!(words >> left >> top >> width >> height) || !std::getline(words >> std::ws, path)) continue;
        if (path.back() == '\r') path.pop_back();
        std::wstring wide(path.size(), L'\0');
        wide.resize(MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), wide.data(), static_cast<int>(wide.size())));
        // A game that changes the screen's mode ends a duplication, so that is tried again.
        for (int tries = 0; tries < 5; tries++) {
            try {
                save({left, top, left + width, top + height}, wide);
                break;
            } catch (const std::exception& error) {
                log << path << ": " << error.what() << std::endl;
                Sleep(150);
            }
        }
    }
    Gdiplus::GdiplusShutdown(token);
}
