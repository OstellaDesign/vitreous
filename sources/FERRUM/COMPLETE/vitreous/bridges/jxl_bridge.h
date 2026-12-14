/*
 * JXL_BRIDGE -- JPEG XL decoder via libjxl
 *
 * AUTHOR: Star Seeker
 */
#pragma once

#ifdef JXL_BRIDGE_EXPORTS
#define JXL_BAPI __declspec(dllexport)
#else
#define JXL_BAPI __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

JXL_BAPI unsigned char* jxl_decode(const char* path, int* out_w, int* out_h);
JXL_BAPI void jxl_free_pixels(unsigned char* pixels);

#ifdef __cplusplus
}
#endif
