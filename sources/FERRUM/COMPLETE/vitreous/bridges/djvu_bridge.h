/*
 * DJVU_BRIDGE -- DjVu decoder via djvulibre
 *
 * AUTHOR: Star Seeker
 */
#pragma once

#ifdef DJVU_BRIDGE_EXPORTS
#define DJVU_API __declspec(dllexport)
#else
#define DJVU_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef void* DjvuHandle;

DJVU_API DjvuHandle djvu_open(const char* path);
DJVU_API void djvu_close(DjvuHandle handle);
DJVU_API int djvu_page_count(DjvuHandle handle);
DJVU_API unsigned char* djvu_render_page(DjvuHandle handle, int page, float zoom, int* out_w, int* out_h);
DJVU_API void djvu_free_pixels(unsigned char* pixels);

#ifdef __cplusplus
}
#endif
