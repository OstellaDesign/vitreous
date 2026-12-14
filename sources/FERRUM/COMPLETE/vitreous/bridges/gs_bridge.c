/*
 * GS_BRIDGE -- Implementation
 * Loads gsdll64.dll via LoadLibrary, calls gsapi to convert PS->PDF.
 * Compiled as a standalone DLL alongside gsdll64.dll.
 *
 * AUTHOR: Star Seeker
 */

#define GS_BRIDGE_EXPORTS
#include "gs_bridge.h"
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* Ghostscript API function signatures (from iapi.h) */
typedef int (__stdcall *fn_gsapi_new_instance)(void** inst, void* caller);
typedef void (__stdcall *fn_gsapi_delete_instance)(void* inst);
typedef int (__stdcall *fn_gsapi_set_arg_encoding)(void* inst, int encoding);
typedef int (__stdcall *fn_gsapi_init_with_args)(void* inst, int argc, char** argv);
typedef int (__stdcall *fn_gsapi_exit)(void* inst);

#define GS_ARG_ENCODING_UTF8 1

static HMODULE g_gsdll = NULL;
static INIT_ONCE g_gs_once = INIT_ONCE_STATIC_INIT;
static fn_gsapi_new_instance     pfn_new_instance = NULL;
static fn_gsapi_delete_instance  pfn_delete_instance = NULL;
static fn_gsapi_set_arg_encoding pfn_set_arg_encoding = NULL;
static fn_gsapi_init_with_args   pfn_init_with_args = NULL;
static fn_gsapi_exit             pfn_exit = NULL;

/* The maximum includes the terminating NUL. Never accept a truncated module
 * filename, and keep allocation bounded by the Windows extended-path limit. */
#define GS_MODULE_PATH_CAPACITY 32768u

static wchar_t* extended_module_path(wchar_t* path) {
    const wchar_t* prefix;
    size_t prefix_length;
    size_t skip;
    size_t length;
    wchar_t* extended;
    size_t index;
    if (!path) return NULL;
    for (index = 0; path[index]; ++index) if (path[index] == L'/') path[index] = L'\\';
    if (wcsncmp(path, L"\\\\?\\", 4) == 0) return path;
    length = wcslen(path);
    if (length >= 3 && path[1] == L':' && path[2] == L'\\') {
        prefix = L"\\\\?\\"; prefix_length = 4; skip = 0;
    } else if (length >= 2 && path[0] == L'\\' && path[1] == L'\\') {
        prefix = L"\\\\?\\UNC\\"; prefix_length = 8; skip = 2;
    } else {
        free(path);
        return NULL;
    }
    if (length - skip >= GS_MODULE_PATH_CAPACITY - prefix_length) {
        free(path);
        return NULL;
    }
    extended = (wchar_t*)malloc((prefix_length + length - skip + 1) * sizeof(wchar_t));
    if (extended) {
        memcpy(extended, prefix, prefix_length * sizeof(wchar_t));
        memcpy(extended + prefix_length, path + skip, (length - skip + 1) * sizeof(wchar_t));
    }
    free(path);
    return extended;
}

static wchar_t* sibling_runtime_path(void) {
    static const wchar_t sibling[] = L"gsdll64.dll";
    DWORD capacity = 512;
    HMODULE self = NULL;
    wchar_t* module_path = NULL;
    wchar_t* result = NULL;
    wchar_t* slash;
    size_t prefix;
    if (!GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        (LPCWSTR)sibling_runtime_path, &self)) return NULL;
    for (;;) {
        DWORD length;
        module_path = (wchar_t*)malloc((size_t)capacity * sizeof(wchar_t));
        if (!module_path) return NULL;
        length = GetModuleFileNameW(self, module_path, capacity);
        if (length == 0) { free(module_path); return NULL; }
        if (length < capacity) break;
        free(module_path);
        module_path = NULL;
        if (capacity == GS_MODULE_PATH_CAPACITY) return NULL;
        capacity = capacity > GS_MODULE_PATH_CAPACITY / 2
            ? GS_MODULE_PATH_CAPACITY : capacity * 2;
    }
    slash = wcsrchr(module_path, L'\\');
    if (!slash) slash = wcsrchr(module_path, L'/');
    if (!slash) { free(module_path); return NULL; }
    prefix = (size_t)(slash - module_path) + 1;
    if (prefix > GS_MODULE_PATH_CAPACITY - sizeof(sibling) / sizeof(wchar_t)) {
        free(module_path);
        return NULL;
    }
    result = (wchar_t*)malloc((prefix + sizeof(sibling) / sizeof(wchar_t)) * sizeof(wchar_t));
    if (result) {
        memcpy(result, module_path, prefix * sizeof(wchar_t));
        memcpy(result + prefix, sibling, sizeof(sibling));
    }
    free(module_path);
    return extended_module_path(result);
}

static BOOL CALLBACK initialize_gs(PINIT_ONCE once, PVOID parameter, PVOID* context) {
    wchar_t* path;
    HMODULE runtime;
    fn_gsapi_new_instance new_instance;
    fn_gsapi_delete_instance delete_instance;
    fn_gsapi_set_arg_encoding set_arg_encoding;
    fn_gsapi_init_with_args init_with_args;
    fn_gsapi_exit exit_instance;
    (void)once;
    (void)parameter;
    (void)context;
    path = sibling_runtime_path();
    if (!path) return 0;
    runtime = LoadLibraryExW(path, NULL,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    free(path);
    if (!runtime) return 0;
    new_instance = (fn_gsapi_new_instance)GetProcAddress(runtime, "gsapi_new_instance");
    delete_instance = (fn_gsapi_delete_instance)GetProcAddress(runtime, "gsapi_delete_instance");
    set_arg_encoding = (fn_gsapi_set_arg_encoding)GetProcAddress(runtime, "gsapi_set_arg_encoding");
    init_with_args = (fn_gsapi_init_with_args)GetProcAddress(runtime, "gsapi_init_with_args");
    exit_instance = (fn_gsapi_exit)GetProcAddress(runtime, "gsapi_exit");
    /* UTF-8 support is part of this bridge's path contract, not optional. */
    if (!new_instance || !delete_instance || !set_arg_encoding || !init_with_args || !exit_instance) {
        FreeLibrary(runtime);
        return 0;
    }
    pfn_new_instance = new_instance;
    pfn_delete_instance = delete_instance;
    pfn_set_arg_encoding = set_arg_encoding;
    pfn_init_with_args = init_with_args;
    pfn_exit = exit_instance;
    g_gsdll = runtime;
    return TRUE;
}

static int ensure_gs(void) {
    // Successful initialization publishes the complete function table before
    // any caller returns. FALSE leaves INIT_ONCE retryable after a load/export
    // failure; no caller can observe a partially initialized table.
    return InitOnceExecuteOnce(&g_gs_once, initialize_gs, NULL, NULL) != FALSE;
}

GS_API int gs_ps_to_pdf(const char* ps_path, const char* pdf_path) {
    static const char output_prefix[] = "-sOutputFile=";
    size_t output_length;
    char* out_arg;
    void* inst = NULL;
    int rc;
    int exit_rc;
    char* gs_argv[] = {
        "gs",                /* argv[0] = program name */
        "-dSAFER",
        "-dNOPAUSE",
        "-dBATCH",
        "-dEPSCrop",
        "-sDEVICE=pdfwrite",
        "-dQUIET",           /* suppress stdout noise */
        NULL,
        (char*)ps_path
    };
    if (!ps_path || !*ps_path || !pdf_path || !*pdf_path) return -3;
    output_length = strlen(pdf_path);
    if (output_length > SIZE_MAX - sizeof(output_prefix)) return -4;
    out_arg = (char*)malloc(output_length + sizeof(output_prefix));
    if (!out_arg) return -4;
    memcpy(out_arg, output_prefix, sizeof(output_prefix) - 1);
    memcpy(out_arg + sizeof(output_prefix) - 1, pdf_path, output_length + 1);
    gs_argv[7] = out_arg;
    if (!ensure_gs()) { free(out_arg); return -1; }
    rc = pfn_new_instance(&inst, NULL);
    if (rc < 0 || !inst) {
        if (inst) pfn_delete_instance(inst);
        free(out_arg);
        return rc < 0 ? rc : -2;
    }
    rc = pfn_set_arg_encoding(inst, GS_ARG_ENCODING_UTF8);
    if (rc != 0) {
        pfn_delete_instance(inst);
        free(out_arg);
        return rc;
    }
    rc = pfn_init_with_args(inst, 9, gs_argv);
    exit_rc = pfn_exit(inst);
    pfn_delete_instance(inst);
    free(out_arg);

    /* rc == 0 means success, -101 means "quit" (normal for -dBATCH) */
    if (rc != 0 && rc != -101) return rc;
    return exit_rc == 0 || exit_rc == -101 ? 0 : exit_rc;
}
