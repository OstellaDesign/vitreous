#pragma once

// Encoded-file acquisition only. This does not alter decoder/render semantics.
// A single encoded input is limited to 256 MiB before allocation or decoding.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sys/stat.h>
#endif

namespace VitreousBridgeInput {
constexpr std::uint64_t kMaxEncodedBytes = 256ULL * 1024ULL * 1024ULL;

struct FileOps {
    FILE* (*open)(const char* path);
    int (*regular)(FILE* file);
    int (*seek)(FILE* file, std::int64_t offset, int origin);
    std::int64_t (*tell)(FILE* file);
    std::size_t (*read)(void* data, std::size_t bytes, FILE* file);
    int (*error)(FILE* file);
    int (*close)(FILE* file);
};

inline FILE* openUtf8(const char* path) {
    if (!path || !*path) return nullptr;
#ifdef _WIN32
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, nullptr, 0);
    if (length <= 0 || length > 32768) return nullptr;
    // No exception may cross the C decoder ABI if a path allocation fails.
    wchar_t* wide = static_cast<wchar_t*>(std::malloc(static_cast<std::size_t>(length) * sizeof(wchar_t)));
    if (!wide) return nullptr;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, length) != length) {
        std::free(wide);
        return nullptr;
    }
    FILE* file = _wfopen(wide, L"rb");
    std::free(wide);
    return file;
#else
    return std::fopen(path, "rb");
#endif
}

inline int regularFile(FILE* file) {
#ifdef _WIN32
    struct _stat64 info;
    return _fstat64(_fileno(file), &info) == 0 && (info.st_mode & _S_IFMT) == _S_IFREG;
#else
    // Production targets Windows; this branch retains portable stdio tests.
    return file != nullptr;
#endif
}

inline int seekFile(FILE* file, std::int64_t offset, int origin) {
#ifdef _WIN32
    return _fseeki64(file, offset, origin);
#else
    return fseeko(file, static_cast<off_t>(offset), origin);
#endif
}
inline std::int64_t tellFile(FILE* file) {
#ifdef _WIN32
    return _ftelli64(file);
#else
    return static_cast<std::int64_t>(ftello(file));
#endif
}
inline std::size_t readFileBytes(void* data, std::size_t bytes, FILE* file) {
    return std::fread(data, 1, bytes, file);
}
inline const FileOps& systemFileOps() {
    static const FileOps ops{openUtf8, regularFile, seekFile, tellFile,
                             readFileBytes, std::ferror, std::fclose};
    return ops;
}

inline unsigned char* acquire(const char* path, std::size_t* outSize,
                              const FileOps& ops = systemFileOps()) {
    if (outSize) *outSize = 0;
    if (!path || !*path || !outSize) return nullptr;
    FILE* file = ops.open(path);
    if (!file) return nullptr;
    unsigned char* data = nullptr;
    std::int64_t end = -1;
    bool ok = ops.regular(file) != 0 && ops.seek(file, 0, SEEK_END) == 0;
    if (ok) end = ops.tell(file);
    ok = ok && end > 0 && static_cast<std::uint64_t>(end) <= kMaxEncodedBytes
        && static_cast<std::uint64_t>(end) <= std::numeric_limits<std::size_t>::max();
    if (ok) ok = ops.seek(file, 0, SEEK_SET) == 0;
    if (ok) {
        data = static_cast<unsigned char*>(std::malloc(static_cast<std::size_t>(end)));
        ok = data != nullptr;
    }
    if (ok) {
        ok = ops.read(data, static_cast<std::size_t>(end), file) == static_cast<std::size_t>(end)
            && ops.error(file) == 0;
    }
    if (ok) {
        // Reject a file that grew after the initial seek/tell snapshot.
        unsigned char extra;
        ok = ops.read(&extra, 1, file) == 0 && ops.error(file) == 0;
    }
    if (ops.close(file) != 0) ok = false;
    if (!ok) { std::free(data); return nullptr; }
    *outSize = static_cast<std::size_t>(end);
    return data;
}
} // namespace VitreousBridgeInput

// Fixtures compile the actual wrappers with injected I/O. Production uses
// the immutable standard operations; no test hook is exported from a DLL.
#ifndef VITREOUS_BRIDGE_FILE_OPS
#define VITREOUS_BRIDGE_FILE_OPS ::VitreousBridgeInput::systemFileOps()
#endif
