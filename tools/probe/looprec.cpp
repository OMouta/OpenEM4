// Records the sound one process plays, with Windows' per-process loopback (Windows 10 build
// 20348 or later), to a 16-bit stereo WAV at 48 kHz. run.ps1 records the third probe run's sound
// mission with it.
//
//   looprec <process id> <out.wav> <seconds>
//
// It stops early when the process exits. Beside the WAV it writes <out.wav>.txt, lines of
// "<Unix time in ms> <frames so far>", to place the sound against the log.
//
// Build, in a Visual Studio x64 prompt at the repository's root:
//   cl /nologo /std:c++20 /EHsc /O2 tools\probe\looprec.cpp /Fo:build\tools\ /Fe:build\tools\looprec.exe ole32.lib mmdevapi.lib
#define NOMINMAX
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <mmdeviceapi.h>
#include <windows.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void check(HRESULT result, const char* what) {
    if (FAILED(result)) {
        char text[128];
        std::snprintf(text, sizeof text, "%s failed: 0x%08lx", what, static_cast<unsigned long>(result));
        throw std::runtime_error(text);
    }
}

// Signals when the activation has finished. It lives on the stack until then.
struct Activated : IActivateAudioInterfaceCompletionHandler, IAgileObject {
    HANDLE done = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) override {
        SetEvent(done);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == __uuidof(IAgileObject)) *out = static_cast<IAgileObject*>(this);
        else if (id == __uuidof(IUnknown) || id == __uuidof(IActivateAudioInterfaceCompletionHandler)) *out = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
        else {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
};

IAudioClient* open_loopback(DWORD process) {
    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
    params.ProcessLoopbackParams.TargetProcessId = process;
    PROPVARIANT packed{};
    packed.vt = VT_BLOB;
    packed.blob.cbSize = sizeof params;
    packed.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

    Activated handler;
    IActivateAudioInterfaceAsyncOperation* operation = nullptr;
    check(ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &packed, &handler, &operation), "ActivateAudioInterfaceAsync");
    WaitForSingleObject(handler.done, INFINITE);
    HRESULT result = E_FAIL;
    IUnknown* activated = nullptr;
    check(operation->GetActivateResult(&result, &activated), "GetActivateResult");
    check(result, "The activation");
    IAudioClient* client = nullptr;
    check(activated->QueryInterface(&client), "IAudioClient");
    return client;
}

void write_header(std::FILE* file, std::uint32_t frames) {
    const std::uint32_t bytes = frames * 4;
#pragma pack(push, 1)
    const struct {
        char riff[4]{'R', 'I', 'F', 'F'};
        std::uint32_t size;
        char wave[8]{'W', 'A', 'V', 'E', 'f', 'm', 't', ' '};
        std::uint32_t format_size = 16;
        std::uint16_t format = 1, channels = 2;
        std::uint32_t rate = 48000, bytes_a_second = 192000;
        std::uint16_t bytes_a_frame = 4, bits = 16;
        char data[4]{'d', 'a', 't', 'a'};
        std::uint32_t data_size;
    } header{.size = 36 + bytes, .data_size = bytes};
#pragma pack(pop)
    std::fseek(file, 0, SEEK_SET);
    std::fwrite(&header, sizeof header, 1, file);
}

void record(DWORD id, const std::string& path, long seconds) {
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, id);
    if (!process) throw std::runtime_error("no such process");
    check(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "CoInitializeEx");
    IAudioClient* client = open_loopback(id);
    WAVEFORMATEX format{.wFormatTag = WAVE_FORMAT_PCM, .nChannels = 2, .nSamplesPerSec = 48000, .nAvgBytesPerSec = 192000, .nBlockAlign = 4, .wBitsPerSample = 16, .cbSize = 0};
    check(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM, 2'000'000, 0, &format, nullptr), "Initialize");
    // Polled more slowly than its packets of 10 ms, a process loopback drops some.
    const HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    check(client->SetEventHandle(ready), "SetEventHandle");
    IAudioCaptureClient* capture = nullptr;
    check(client->GetService(IID_PPV_ARGS(&capture)), "IAudioCaptureClient");

    std::FILE* wav = std::fopen(path.c_str(), "wb");
    std::FILE* times = std::fopen((path + ".txt").c_str(), "w");
    if (!wav || !times) throw std::runtime_error("cannot write " + path);
    write_header(wav, 0);
    check(client->Start(), "Start");

    std::uint32_t frames = 0;
    long long timed = 0;
    std::vector<std::byte> silence;
    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < std::chrono::seconds(seconds) && WaitForSingleObject(process, 0) == WAIT_TIMEOUT) {
        WaitForSingleObject(ready, 100);
        UINT32 count = 0;
        while (SUCCEEDED(capture->GetNextPacketSize(&count)) && count > 0) {
            BYTE* data = nullptr;
            DWORD flags = 0;
            if (FAILED(capture->GetBuffer(&data, &count, &flags, nullptr, nullptr))) break;
            if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                silence.assign(count * 4, std::byte{});
                std::fwrite(silence.data(), 4, count, wav);
            } else std::fwrite(data, 4, count, wav);
            frames += count;
            capture->ReleaseBuffer(count);
        }
        const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch());
        if (now.count() - timed < 100) continue;
        timed = now.count();
        std::fprintf(times, "%lld %u\n", static_cast<long long>(now.count()), frames);
    }
    client->Stop();
    write_header(wav, frames);
    std::fclose(wav);
    std::fclose(times);
    std::printf("%u frames\n", frames);
}
}

int main(int argc, char** argv) try {
    if (argc != 4) {
        std::fputs("usage: looprec <process id> <out.wav> <seconds>\n", stderr);
        return 2;
    }
    record(std::strtoul(argv[1], nullptr, 10), argv[2], std::strtol(argv[3], nullptr, 10));
} catch (const std::exception& error) {
    std::fprintf(stderr, "looprec: %s\n", error.what());
    return 1;
}
