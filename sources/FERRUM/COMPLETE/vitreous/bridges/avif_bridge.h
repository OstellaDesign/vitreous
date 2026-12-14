/*
 * AVIF_BRIDGE -- AVIF decoder via libavif + dav1d
 *
 * AUTHOR: Star Seeker
 */
#pragma once

#ifdef AVIF_BRIDGE_EXPORTS
#define VITREOUS_AVIF_API __declspec(dllexport)
#else
#define VITREOUS_AVIF_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

VITREOUS_AVIF_API unsigned char* avif_decode(const char* path, int* out_w, int* out_h);
VITREOUS_AVIF_API void avif_free_pixels(unsigned char* pixels);

#ifdef __cplusplus
}
#endif
