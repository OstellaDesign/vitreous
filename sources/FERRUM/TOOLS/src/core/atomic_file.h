/* Internal checked file transactions, shared by cube and PNG output.
 * Extracted without behavioral changes from armistice_io.c. Static linkage
 * keeps forge_common usable by desktop targets without a new link dependency.
 */
#ifndef ARMISTICE_ATOMIC_FILE_H
#define ARMISTICE_ATOMIC_FILE_H

#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

static int io_write_exact(FILE *fp, const void *data, size_t size) {
    return size == 0 || (fp && data && fwrite(data, 1, size, fp) == size);
}

#ifdef _WIN32
static volatile LONG g_io_temp_sequence = 0;
#else
static unsigned long g_io_temp_sequence = 0;
#endif

static int io_open_unique_temp(const char *target, char **out_path, FILE **out_fp) {
    size_t target_len;
    size_t capacity;
    char *path;
    unsigned int attempt;

    if (!target || !*target || !out_path || !out_fp) return 0;
    *out_path = NULL;
    *out_fp = NULL;
    target_len = strlen(target);
    if (target_len > SIZE_MAX - 80u) return 0;
    capacity = target_len + 80u;
    path = (char *)malloc(capacity);
    if (!path) return 0;

    for (attempt = 0; attempt < 128u; ++attempt) {
#ifdef _WIN32
        unsigned long sequence =
            (unsigned long)InterlockedIncrement(&g_io_temp_sequence);
        HANDLE handle;
        int fd;
        FILE *fp;
        int written = _snprintf_s(path, capacity, _TRUNCATE,
                                  "%s.tmp.%lu.%lu", target,
                                  (unsigned long)GetCurrentProcessId(), sequence);
        if (written < 0 || (size_t)written >= capacity) break;

        handle = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                             FILE_ATTRIBUTE_NORMAL, NULL);
        if (handle == INVALID_HANDLE_VALUE) {
            DWORD error = GetLastError();
            if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS) {
                continue;
            }
            break;
        }
        fd = _open_osfhandle((intptr_t)handle, _O_BINARY | _O_WRONLY);
        if (fd < 0) {
            CloseHandle(handle);
            DeleteFileA(path);
            break;
        }
        fp = _fdopen(fd, "wb");
        if (!fp) {
            _close(fd);
            DeleteFileA(path);
            break;
        }
#else
        unsigned long sequence = ++g_io_temp_sequence;
        int fd;
        FILE *fp;
        int written = snprintf(path, capacity, "%s.tmp.%ld.%lu", target,
                               (long)getpid(), sequence);
        if (written < 0 || (size_t)written >= capacity) break;
        fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            break;
        }
        fp = fdopen(fd, "wb");
        if (!fp) {
            close(fd);
            unlink(path);
            break;
        }
#endif
        *out_path = path;
        *out_fp = fp;
        return 1;
    }

    free(path);
    return 0;
}

static void io_remove_temp(const char *path) {
    if (!path) return;
#ifdef _WIN32
    DeleteFileA(path);
#else
    unlink(path);
#endif
}

#ifndef _WIN32
static int io_sync_parent_directory(const char *target) {
    char *directory;
    char *slash;
    size_t length = strlen(target);
    int fd;
    int ok;

    directory = (char *)malloc(length + 1u);
    if (!directory) return 0;
    memcpy(directory, target, length + 1u);
    slash = strrchr(directory, '/');
    if (slash) {
        if (slash == directory) slash[1] = '\0';
        else *slash = '\0';
    } else {
        directory[0] = '.';
        directory[1] = '\0';
    }
#ifdef O_DIRECTORY
    fd = open(directory, O_RDONLY | O_DIRECTORY);
#else
    fd = open(directory, O_RDONLY);
#endif
    free(directory);
    if (fd < 0) return 0;
    ok = fsync(fd) == 0;
    close(fd);
    return ok;
}
#endif

static int io_commit_atomic_file(FILE **fp, const char *temp_path,
                                 const char *target_path) {
    int ok = 1;
    int fd;

    if (!fp || !*fp || !temp_path || !target_path) return 0;
    if (fflush(*fp) != 0) ok = 0;
#ifdef _WIN32
    fd = _fileno(*fp);
    if (ok && (fd < 0 || _commit(fd) != 0)) ok = 0;
#else
    fd = fileno(*fp);
    if (ok && (fd < 0 || fsync(fd) != 0)) ok = 0;
#endif
    if (fclose(*fp) != 0) ok = 0;
    *fp = NULL;
    if (!ok) {
        io_remove_temp(temp_path);
        return 0;
    }

#ifdef _WIN32
    if (!MoveFileExA(temp_path, target_path,
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        io_remove_temp(temp_path);
        return 0;
    }
    return 1;
#else
    if (rename(temp_path, target_path) != 0) {
        io_remove_temp(temp_path);
        return 0;
    }
    return io_sync_parent_directory(target_path);
#endif
}

#endif /* ARMISTICE_ATOMIC_FILE_H */
