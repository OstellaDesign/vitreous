#pragma once
#include "../bridge_file_input.h"
#include <iostream>
#include <vector>

namespace InputFixture {
enum class Mode { Valid, OpenFailure, NotRegular, SeekEndFailure, TellFailure,
                  Empty, Oversized, SeekStartFailure, ShortRead, ReadError,
                  Growing, CloseFailure };
inline Mode mode = Mode::Valid;
inline int opens = 0, closes = 0, reads = 0;
inline bool useSystem = false;
inline int fileToken;
inline FILE* open(const char*) {
    ++opens;
    return mode == Mode::OpenFailure ? nullptr : reinterpret_cast<FILE*>(&fileToken);
}
inline int regular(FILE*) { return mode != Mode::NotRegular; }
inline int seek(FILE*, std::int64_t, int origin) {
    return (origin == SEEK_END && mode == Mode::SeekEndFailure)
        || (origin == SEEK_SET && mode == Mode::SeekStartFailure) ? -1 : 0;
}
inline std::int64_t tell(FILE*) {
    if (mode == Mode::TellFailure) return -1;
    if (mode == Mode::Empty) return 0;
    if (mode == Mode::Oversized) return VitreousBridgeInput::kMaxEncodedBytes + 1;
    return 4;
}
inline std::size_t read(void* output, std::size_t bytes, FILE*) {
    ++reads;
    if (reads == 1) {
        const std::size_t count = mode == Mode::ShortRead ? bytes - 1 : bytes;
        std::memset(output, 0x42, count);
        return count;
    }
    if (mode == Mode::Growing) {
        *static_cast<unsigned char*>(output) = 0x43;
        return 1;
    }
    return 0;
}
inline int error(FILE*) { return mode == Mode::ReadError; }
inline int close(FILE*) { ++closes; return mode == Mode::CloseFailure ? -1 : 0; }
inline const VitreousBridgeInput::FileOps& ops() {
    static const VitreousBridgeInput::FileOps injected{open, regular, seek, tell, read, error, close};
    return useSystem ? VitreousBridgeInput::systemFileOps() : injected;
}
inline void reset(Mode value) { mode = value; opens = closes = reads = 0; }
inline bool require(bool condition, const char* reason) {
    if (!condition) std::cerr << "FAIL: " << reason << '\n';
    return condition;
}
using Decode = unsigned char* (*)(const char*, int*, int*);
using Free = void (*)(unsigned char*);

inline bool unicodeFile(Decode decode, Free release, int& decoderCalls) {
#ifdef _WIN32
    wchar_t temporary[32768];
    const DWORD length = GetTempPathW(32768, temporary);
    if (!length || length >= 32768) return false;
    const std::wstring directory = std::wstring(temporary) + L"vitreous input \u03b1 "
        + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64());
    if (!CreateDirectoryW(directory.c_str(), nullptr)) return false;
    const std::wstring path = directory + L"\\sample \u03b2.bin";
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool ok = file != INVALID_HANDLE_VALUE;
    if (ok) {
        DWORD written = 0;
        ok = WriteFile(file, "seed", 4, &written, nullptr) && written == 4;
        CloseHandle(file);
    }
    if (ok) {
        const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path.c_str(), -1, nullptr, 0, nullptr, nullptr);
        std::vector<char> utf8(static_cast<std::size_t>(count > 0 ? count : 1));
        ok = count > 0 && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path.c_str(), -1, utf8.data(), count, nullptr, nullptr) == count;
        useSystem = true;
        decoderCalls = 0;
        int w = 17, h = 19;
        unsigned char* pixels = ok ? decode(utf8.data(), &w, &h) : nullptr;
        ok = ok && pixels && w == 1 && h == 1 && decoderCalls == 1;
        release(pixels);
        decoderCalls = 0;
        pixels = decode("\xc3\x28", &w, &h);
        ok = ok && !pixels && decoderCalls == 0 && w == 0 && h == 0;
        release(pixels);
        // Pass the actual directory to the acquisition helper, not the file.
        const int directoryCount = WideCharToMultiByte(CP_UTF8, 0, directory.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (directoryCount > 0) {
            std::vector<char> directoryUtf8(static_cast<std::size_t>(directoryCount));
            if (WideCharToMultiByte(CP_UTF8, 0, directory.c_str(), -1, directoryUtf8.data(), directoryCount, nullptr, nullptr) != directoryCount) {
                ok = false;
            } else {
                decoderCalls = 0;
                pixels = decode(directoryUtf8.data(), &w, &h);
                ok = ok && !pixels && decoderCalls == 0;
                release(pixels);
            }
        } else {
            ok = false;
        }
        useSystem = false;
    }
    if (file != INVALID_HANDLE_VALUE && !DeleteFileW(path.c_str())) ok = false;
    if (!RemoveDirectoryW(directory.c_str())) ok = false;
    return require(ok, "UTF-8/spaced input, malformed UTF-8 and directory rejection");
#else
    (void)decode; (void)release; (void)decoderCalls;
    return true;
#endif
}

inline int run(Decode decode, Free release, int& decoderCalls) {
    const Mode cases[]{Mode::OpenFailure, Mode::NotRegular, Mode::SeekEndFailure,
        Mode::TellFailure, Mode::Empty, Mode::Oversized, Mode::SeekStartFailure,
        Mode::ShortRead, Mode::ReadError, Mode::Growing, Mode::CloseFailure};
    for (const Mode value : cases) {
        reset(value);
        decoderCalls = 0;
        int w = 17, h = 19;
        unsigned char* pixels = decode("fixture.bin", &w, &h);
        const bool ok = !pixels && decoderCalls == 0 && w == 0 && h == 0
            && closes == (value == Mode::OpenFailure ? 0 : 1);
        release(pixels);
        if (!require(ok, "failed file acquisition must close input and never invoke decoder")) return 1;
    }
    reset(Mode::Valid);
    decoderCalls = 0;
    int w = 17, h = 19;
    unsigned char* pixels = decode("fixture.bin", &w, &h);
    const bool valid = pixels && w == 1 && h == 1 && decoderCalls == 1
        && closes == 1 && reads == 2 && pixels[0] == 1 && pixels[3] == 4;
    release(pixels);
    if (!require(valid, "valid acquisition preserves decoder output ABI")) return 1;
    for (const char* path : {static_cast<const char*>(nullptr), ""}) {
        reset(Mode::Valid);
        decoderCalls = 0;
        pixels = decode(path, &w, &h);
        const bool rejected = !pixels && opens == 0 && decoderCalls == 0 && w == 0 && h == 0;
        release(pixels);
        if (!require(rejected, "empty/null input must not open or decode")) return 1;
    }
    if (!unicodeFile(decode, release, decoderCalls)) return 1;
    std::cout << "PASS: actual bridge bounded input and injected I/O contracts\n";
    return 0;
}
} // namespace InputFixture

#undef VITREOUS_BRIDGE_FILE_OPS
#define VITREOUS_BRIDGE_FILE_OPS ::InputFixture::ops()
