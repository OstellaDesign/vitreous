/* Fake Ghostscript ABI for the actual wrapper fixture; no decoder or output. */
#include <windows.h>
#include <stdlib.h>
#include <string.h>

#define FIXTURE_API __declspec(dllexport)
static int mode;
static volatile LONG calls[6];
static char* arguments[16];
static SRWLOCK argument_lock = SRWLOCK_INIT;

FIXTURE_API void __stdcall gs_fake_reset(int value) {
    int index;
    mode = value;
    for (index = 0; index < 6; ++index) InterlockedExchange(&calls[index], 0);
    AcquireSRWLockExclusive(&argument_lock);
    for (index = 0; index < 16; ++index) {
        free(arguments[index]);
        arguments[index] = NULL;
    }
    ReleaseSRWLockExclusive(&argument_lock);
}
FIXTURE_API int __stdcall gs_fake_count(int index) {
    return index >= 0 && index < 6 ? InterlockedCompareExchange(&calls[index], 0, 0) : -1;
}
FIXTURE_API const char* __stdcall gs_fake_argument(int index) {
    return index >= 0 && index < 16 ? arguments[index] : NULL;
}
FIXTURE_API int __stdcall gsapi_new_instance(void** instance, void* caller) {
    (void)caller;
    InterlockedIncrement(&calls[0]);
    *instance = malloc(1);
    if (!*instance) return -90;
    return mode == 4 ? -45 : 0;
}
FIXTURE_API void __stdcall gsapi_delete_instance(void* instance) {
    InterlockedIncrement(&calls[4]);
    free(instance);
}
#ifndef GS_FAKE_OMIT_ENCODING
FIXTURE_API int __stdcall gsapi_set_arg_encoding(void* instance, int encoding) {
    (void)instance;
    InterlockedIncrement(&calls[1]);
    if (encoding != 1) return -91;
    return mode == 1 ? -42 : 0;
}
#endif
#ifndef GS_FAKE_OMIT_INIT
FIXTURE_API int __stdcall gsapi_init_with_args(void* instance, int argc, char** argv) {
    int index;
    (void)instance;
    InterlockedIncrement(&calls[2]);
    InterlockedExchange(&calls[5], argc);
    if (argc < 0 || argc > 16) return -92;
    AcquireSRWLockExclusive(&argument_lock);
    for (index = 0; index < argc; ++index) {
        const size_t size = strlen(argv[index]) + 1;
        free(arguments[index]);
        arguments[index] = (char*)malloc(size);
        if (!arguments[index]) { ReleaseSRWLockExclusive(&argument_lock); return -93; }
        memcpy(arguments[index], argv[index], size);
    }
    ReleaseSRWLockExclusive(&argument_lock);
    return mode == 2 ? -43 : -101;
}
#endif
FIXTURE_API int __stdcall gsapi_exit(void* instance) {
    (void)instance;
    InterlockedIncrement(&calls[3]);
    return mode == 3 ? -44 : 0;
}
