/*
 * JXL_BRIDGE -- Implementation
 * Links libjxl statically.
 *
 * AUTHOR: Star Seeker
 */

#define JXL_BRIDGE_EXPORTS
#include "jxl_bridge.h"
#include "bridge_file_input.h"
#include "bridge_limits.h"

#include <jxl/decode.h>
#include <jxl/decode_cxx.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

JXL_BAPI unsigned char* jxl_decode(const char* path, int* out_w, int* out_h) {
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!path || !*path || !out_w || !out_h) return NULL;
    size_t size = 0;
    uint8_t* data = VitreousBridgeInput::acquire(path, &size, VITREOUS_BRIDGE_FILE_OPS);
    if (!data) return NULL;

    auto dec = JxlDecoderMake(NULL);
    if (!dec) { free(data); return NULL; }

    if (JxlDecoderSubscribeEvents(dec.get(),
            JXL_DEC_BASIC_INFO | JXL_DEC_FULL_IMAGE) != JXL_DEC_SUCCESS) {
        dec.reset();
        free(data);
        return NULL;
    }

    if (JxlDecoderSetInput(dec.get(), data, size) != JXL_DEC_SUCCESS) {
        dec.reset();
        free(data);
        return NULL;
    }
    JxlDecoderCloseInput(dec.get());

    JxlBasicInfo info;
    memset(&info, 0, sizeof(info));
    VitreousRgbaLayout layout = {};
    unsigned char* pixels = NULL;
    bool haveInfo = false;
    bool haveBuffer = false;

    for (;;) {
        JxlDecoderStatus status = JxlDecoderProcessInput(dec.get());

        if (status == JXL_DEC_BASIC_INFO) {
            if (haveInfo || pixels) break;
            if (JxlDecoderGetBasicInfo(dec.get(), &info) != JXL_DEC_SUCCESS)
                break;
            if (info.xsize == 0 || info.ysize == 0
                || info.xsize > VITREOUS_BRIDGE_MAX_DIMENSION
                || info.ysize > VITREOUS_BRIDGE_MAX_DIMENSION
                || !vitreous_checked_rgba_layout(static_cast<int>(info.xsize),
                                                static_cast<int>(info.ysize), &layout))
                break;
            haveInfo = true;
        } else if (status == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
            if (!haveInfo || haveBuffer || pixels) break;
            JxlPixelFormat fmt = {4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
            size_t bufsize = 0;
            if (JxlDecoderImageOutBufferSize(dec.get(), &fmt, &bufsize) != JXL_DEC_SUCCESS
                || bufsize != layout.bytes) break;
            pixels = (unsigned char*)malloc(bufsize);
            if (!pixels) break;
            if (JxlDecoderSetImageOutBuffer(dec.get(), &fmt, pixels, bufsize) != JXL_DEC_SUCCESS)
                break;
            haveBuffer = true;
        } else if (status == JXL_DEC_FULL_IMAGE) {
            if (!haveInfo || !haveBuffer || !pixels) break;
            // Preserve the existing first-complete-image ABI. No second frame
            // is requested, and an early FULL_IMAGE can never return a buffer.
            *out_w = static_cast<int>(info.xsize);
            *out_h = static_cast<int>(info.ysize);
            dec.reset();
            free(data);
            return pixels;
        } else {
            break;  /* error or done */
        }
    }

    dec.reset();
    free(data);
    free(pixels);
    return NULL;
}

JXL_BAPI void jxl_free_pixels(unsigned char* pixels) {
    free(pixels);
}
