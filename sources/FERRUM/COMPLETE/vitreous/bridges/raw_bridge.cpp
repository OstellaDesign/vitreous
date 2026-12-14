/* RAW_BRIDGE -- bounded LibRaw decoding. Vendor original retained.
 * Returned memory belongs to this DLL and must use raw_free_pixels.
 * AUTHOR: Star Seeker */
#define RAW_BRIDGE_EXPORTS
#include "raw_bridge.h"
#include "bridge_limits.h"
#include <libraw/libraw.h>
#include <windows.h>
#include <memory>
#include <string>
#include <stdlib.h>

static bool raw_format_valid(int width, int height, int channels, int bits, VitreousRgbaLayout* layout)
{
    return bits == 8 && (channels == 1 || channels == 3 || channels == 4) &&
           vitreous_checked_rgba_layout(width, height, layout);
}
RAW_API unsigned char* raw_decode(const char* path, int* out_w, int* out_h)
{
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!path || !*path || !out_w || !out_h) return NULL;
    try {
        // The caller's C ABI path is UTF-8; LibRaw's narrow Windows overload is not.
        const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
        if (count <= 1) return NULL;
        std::wstring wide_path((size_t)count, L'\0');
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide_path.data(), count)) return NULL;
        LibRaw raw;
        if (raw.open_file(wide_path.c_str()) != LIBRAW_SUCCESS) return NULL;
        VitreousRgbaLayout layout;
        if (!vitreous_checked_rgba_layout(raw.imgdata.sizes.width, raw.imgdata.sizes.height, &layout)) return NULL;
        if (raw.unpack() != LIBRAW_SUCCESS) return NULL;
        raw.imgdata.params.use_auto_wb = 1;
        raw.imgdata.params.bright = 1.0f;
        raw.imgdata.params.output_bps = 8;
        raw.imgdata.params.output_color = 1;
        raw.imgdata.params.no_auto_bright = 0;
        if (raw.dcraw_process() != LIBRAW_SUCCESS) return NULL;
        int width = 0, height = 0, channels = 0, bits = 0;
        raw.get_mem_image_format(&width, &height, &channels, &bits);
        if (!raw_format_valid(width, height, channels, bits, &layout)) return NULL;
        using Image = std::unique_ptr<libraw_processed_image_t, decltype(&LibRaw::dcraw_clear_mem)>;
        Image img(raw.dcraw_make_mem_image(), &LibRaw::dcraw_clear_mem);
        if (!img || img->type != LIBRAW_IMAGE_BITMAP ||
            !raw_format_valid(img->width, img->height, img->colors, img->bits, &layout)) return NULL;
        const size_t source_bytes = layout.pixels * (size_t)img->colors;
        if ((size_t)img->data_size < source_bytes) return NULL;
        unsigned char* rgba = (unsigned char*)malloc(layout.bytes);
        if (!rgba) return NULL;
        for (size_t i = 0; i < layout.pixels; ++i) {
            const unsigned char* pixel = img->data + i * img->colors;
            rgba[i * 4] = pixel[0];
            rgba[i * 4 + 1] = pixel[img->colors == 1 ? 0 : 1];
            rgba[i * 4 + 2] = pixel[img->colors == 1 ? 0 : 2];
            rgba[i * 4 + 3] = 255;
        }
        *out_w = img->width;
        *out_h = img->height;
        return rgba;
    } catch (...) {
        return NULL; // Do not let C++ decoder/allocation exceptions cross the C ABI.
    }
}
RAW_API void raw_free_pixels(unsigned char* pixels) { free(pixels); }
