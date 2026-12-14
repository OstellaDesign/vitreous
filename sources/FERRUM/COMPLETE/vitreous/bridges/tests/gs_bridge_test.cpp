// Actual bridge + fake runtime fixture. Only an owned hidden child is launched;
// no Ghostscript installation, decoder, graphics, model or application is used.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {
std::wstring extended(std::wstring value) {
    std::replace(value.begin(), value.end(), L'/', L'\\');
    if (value.rfind(L"\\\\?\\", 0) == 0) return value;
    if (value.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + value.substr(2);
    return L"\\\\?\\" + value;
}
std::wstring absolute(const wchar_t* value) {
    wchar_t buffer[32768];
    const DWORD length = GetFullPathNameW(value, 32768, buffer, nullptr);
    return length && length < 32768 ? std::wstring(buffer, length) : std::wstring{};
}
std::wstring quote(const std::wstring& value) {
    std::wstring result = L"\"";
    std::size_t slashes = 0;
    for (wchar_t c : value) {
        if (c == L'\\') { ++slashes; continue; }
        if (c == L'\"') result.append(slashes * 2 + 1, L'\\');
        else result.append(slashes, L'\\');
        result.push_back(c);
        slashes = 0;
    }
    result.append(slashes * 2, L'\\');
    return result + L'\"';
}
bool require(bool ok, const char* reason) {
    if (!ok) std::cerr << "FAIL: " << reason << '\n';
    return ok;
}
using Convert = int (*)(const char*, const char*);
using Reset = void (__stdcall *)(int);
using Count = int (__stdcall *)(int);
using Argument = const char* (__stdcall *)(int);

int child(const std::wstring& directory, const std::wstring& mode) {
    const DWORD flags = LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32;
    HMODULE bridge = LoadLibraryExW(extended(directory + L"\\gs_bridge.dll").c_str(), nullptr, flags);
    if (!require(bridge != nullptr, "load actual bridge in Unicode long module directory")) return 10;
    const auto convert = reinterpret_cast<Convert>(GetProcAddress(bridge, "gs_ps_to_pdf"));
    if (!require(convert != nullptr, "actual bridge export")) return 11;
    if (mode == L"retry_runtime") {
        if (!require(convert("input.ps", "output.pdf") != 0, "missing sibling runtime must fail")) return 17;
        if (!CopyFileW(extended(directory + L"\\pending_runtime.dll").c_str(),
                       extended(directory + L"\\gsdll64.dll").c_str(), TRUE)) return 18;
    }
    HMODULE runtime = LoadLibraryExW(extended(directory + L"\\gsdll64.dll").c_str(), nullptr, flags);
    if (!require(runtime != nullptr, "load fake runtime in Unicode long module directory")) return 10;
    const auto reset = reinterpret_cast<Reset>(GetProcAddress(runtime, "gs_fake_reset"));
    const auto count = reinterpret_cast<Count>(GetProcAddress(runtime, "gs_fake_count"));
    const auto argument = reinterpret_cast<Argument>(GetProcAddress(runtime, "gs_fake_argument"));
    if (!require(convert && reset && count && argument, "fixture and bridge exports")) return 11;
    reset(0);
    if (!require(convert(nullptr, "out.pdf") != 0 && convert("", "out.pdf") != 0
        && convert("in.ps", nullptr) != 0 && convert("in.ps", "") != 0
        && count(0) == 0, "null/empty arguments rejected before Ghostscript instance creation")) return 12;
    if (mode == L"success" || mode == L"retry_runtime") {
        for (const std::size_t bytes : {262u, 263u, 264u, 1024u}) {
            const std::string prefix = u8"C:/output \u03b1 folder/";
            std::string path = prefix;
            while (bytes - path.size() > 80) path += std::string(48, 'x') + "/";
            path += std::string(bytes - path.size() - 4, 'y') + ".pdf";
            const std::string input = u8"C:/input \u03b2 folder/input.ps";
            reset(0);
            const int result = convert(input.c_str(), path.c_str());
            const std::string expected = "-sOutputFile=" + path;
            if (!require(result == 0 && path.size() == bytes && argument(7) && argument(8)
                && expected == argument(7) && input == argument(8) && count(5) == 9
                && count(0) == 1 && count(1) == 1 && count(2) == 1 && count(3) == 1 && count(4) == 1,
                "complete 262/263/264/1024 UTF-8-byte output argument and lifecycle")) return 13;
        }
    } else if (mode == L"concurrent") {
        reset(0);
        HANDLE start = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!start) return 19;
        std::atomic<int> failures{0};
        std::vector<std::thread> workers;
        for (int index = 0; index < 8; ++index) workers.emplace_back([&] {
            if (WaitForSingleObject(start, 5000) != WAIT_OBJECT_0
                || convert("input.ps", "output.pdf") != 0) ++failures;
        });
        SetEvent(start);
        for (auto& worker : workers) worker.join();
        CloseHandle(start);
        if (!require(failures == 0 && count(0) == 8 && count(1) == 8
            && count(2) == 8 && count(3) == 8 && count(4) == 8,
            "concurrent first conversions see the complete initialized API table")) return 20;
    } else if (mode == L"missing_encoding" || mode == L"missing_init") {
        reset(0);
        if (!require(convert("input.ps", "output.pdf") != 0 && count(0) == 0,
                     "missing required export must not create an instance")) return 14;
    } else {
        int configured = 0, expected = 0;
        if (mode == L"encoding_fail") { configured = 1; expected = -42; }
        else if (mode == L"init_fail") { configured = 2; expected = -43; }
        else if (mode == L"exit_fail") { configured = 3; expected = -44; }
        else if (mode == L"new_fail") { configured = 4; expected = -45; }
        else return 15;
        reset(configured);
        const int result = convert("input.ps", "output.pdf");
        const int initialized = configured == 2 || configured == 3 ? 1 : 0;
        if (!require(result == expected && count(0) == 1 && count(4) == 1
            && count(1) == (configured == 4 ? 0 : 1) && count(2) == initialized && count(3) == initialized,
            "encoding/new/init/exit failure must remain failure and clean instance exactly once")) return 16;
    }
    return 0;
}

struct OwnedFixture {
    std::vector<std::wstring> directories;
    std::vector<std::wstring> files;
    bool clean() {
        bool ok = true;
        for (auto it = files.rbegin(); it != files.rend(); ++it) {
            if (!DeleteFileW(extended(*it).c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) ok = false;
        }
        for (auto it = directories.rbegin(); it != directories.rend(); ++it) {
            if (!RemoveDirectoryW(extended(*it).c_str())) ok = false;
        }
        files.clear(); directories.clear();
        return ok;
    }
    ~OwnedFixture() { clean(); }
    bool addDirectory(const std::wstring& path) {
        if (!CreateDirectoryW(extended(path).c_str(), nullptr)) return false;
        directories.push_back(path);
        return true;
    }
    bool copy(const std::wstring& from, const std::wstring& to) {
        // Every destination is inside an exclusively created owned directory.
        files.push_back(to);
        return CopyFileW(extended(from).c_str(), extended(to).c_str(), TRUE) != 0;
    }
};
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 4 && std::wstring(argv[1]) == L"--child") return child(argv[2], argv[3]);
    if (argc != 4) {
        std::cerr << "usage: gs_bridge_test <bridge.dll> <fake-runtime.dll> <mode>\n";
        return 64;
    }
    const std::wstring bridge = absolute(argv[1]), runtime = absolute(argv[2]);
    if (bridge.empty() || runtime.empty()) return 65;
    wchar_t temporary[32768], executable[32768];
    const DWORD temporaryLength = GetTempPathW(32768, temporary);
    const DWORD executableLength = GetModuleFileNameW(nullptr, executable, 32768);
    if (!temporaryLength || temporaryLength >= 32768 || !executableLength || executableLength >= 32768) return 66;
    OwnedFixture fixture;
    std::wstring directory = std::wstring(temporary) + L"vitreous_gs_"
        + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64());
    if (!fixture.addDirectory(directory)) return 67;
    directory += L"\\Unicode \u03b1 spaced module";
    if (!fixture.addDirectory(directory)) return 68;
    // Exceed both legacy MAX_PATH and the production lookup's first 512-char
    // allocation, proving the bounded growth path with actual Windows DLLs.
    while (directory.size() < 700) {
        directory += L"\\" + std::wstring(48, L'x');
        if (!fixture.addDirectory(directory)) return 69;
    }
    if (!fixture.copy(bridge, directory + L"\\gs_bridge.dll")) return 70;
    if (std::wstring(argv[3]) == L"retry_runtime") {
        if (!fixture.copy(runtime, directory + L"\\pending_runtime.dll")) return 70;
        fixture.files.push_back(directory + L"\\gsdll64.dll"); // Created only by the owned child.
    } else if (!fixture.copy(runtime, directory + L"\\gsdll64.dll")) return 70;
    std::wstring command = quote(executable) + L" --child " + quote(directory) + L" " + quote(argv[3]);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &startup, &process)) return 71;
    CloseHandle(process.hThread);
    const DWORD waited = WaitForSingleObject(process.hProcess, 15000);
    DWORD exitCode = 72;
    if (waited != WAIT_OBJECT_0) {
        // Only this fixture's own child can be terminated on a bounded timeout.
        TerminateProcess(process.hProcess, 72);
        WaitForSingleObject(process.hProcess, 5000);
    } else if (!GetExitCodeProcess(process.hProcess, &exitCode)) exitCode = 73;
    CloseHandle(process.hProcess);
    if (!fixture.clean() && exitCode == 0) exitCode = 74;
    if (exitCode != 0) std::wcerr << L"FAIL: GS fixture mode=" << argv[3] << L" child_exit=" << exitCode << L'\n';
    else std::cout << "PASS: actual GS bridge, Unicode/spaced long module path, fake runtime contract\n";
    return static_cast<int>(exitCode);
}
