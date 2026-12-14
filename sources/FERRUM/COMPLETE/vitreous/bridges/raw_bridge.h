/*
 * RAW_BRIDGE -- Camera RAW decoder via LibRaw
 * Decodes CR2, NEF, ARW, DNG, RAF, ORF, RW2, PEF, etc.
 * Compiled as DLL, loaded at runtime by Vitreous.
 *
 * AUTHOR: Star Seeker
 */
#pragma once

#ifdef RAW_BRIDGE_EXPORTS
#define RAW_API __declspec(dllexport)
#else
#define RAW_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Decode a camera RAW file to RGBA pixels.
 * Returns pixel data (caller must free with raw_free_pixels).
 * out_w/out_h receive image dimensions.
 * Returns NULL on failure.
 */
RAW_API unsigned char* raw_decode(const char* path, int* out_w, int* out_h);

/* Free pixel data returned by raw_decode */
RAW_API void raw_free_pixels(unsigned char* pixels);

#ifdef __cplusplus
}
#endif
