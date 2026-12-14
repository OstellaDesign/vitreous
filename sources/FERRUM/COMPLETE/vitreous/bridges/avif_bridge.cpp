/*
 * AVIF_BRIDGE -- Implementation
 * Links libavif + dav1d statically.
 *
 * AUTHOR: Star Seeker
 */

#define AVIF_BRIDGE_EXPORTS
#include "avif_bridge.h"
#include "bridge_file_input.h"
#include <avif/avif.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

VITREOUS_AVIF_API unsigned char* avif_decode(const char* path, int* out_w, int* out_h) {
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!path || !*path || !out_w || !out_h) return NULL;
    size_t fileSize = 0;
    uint8_t* fileData = VitreousBridgeInput::acquire(path, &fileSize, VITREOUS_BRIDGE_FILE_OPS);
    if (!fileData) return NULL;

    avifDecoder* decoder = avifDecoderCreate();
    if (!decoder) { free(fileData); return NULL; }

    avifResult result = avifDecoderSetIOMemory(decoder, fileData, fileSize);
    if (result != AVIF_RESULT_OK) {
        avifDecoderDestroy(decoder);
        free(fileData);
        return NULL;
    }

    result = avifDecoderParse(decoder);
    if (result != AVIF_RESULT_OK) {
        avifDecoderDestroy(decoder);
        free(fileData);
        return NULL;
    }

    result = avifDecoderNextImage(decoder);
    if (result != AVIF_RESULT_OK) {
        avifDecoderDestroy(decoder);
        free(fileData);
        return NULL;
    }

    avifRGBImage rgb;
    memset(&rgb, 0, sizeof(rgb));
    avifRGBImageSetDefaults(&rgb, decoder->image);
    rgb.depth = 8;
    rgb.format = AVIF_RGB_FORMAT_RGBA;
    result = avifRGBImageAllocatePixels(&rgb);
    if (result != AVIF_RESULT_OK || !rgb.pixels) {
        avifRGBImageFreePixels(&rgb);
        avifDecoderDestroy(decoder);
        free(fileData);
        return NULL;
    }

    result = avifImageYUVToRGB(decoder->image, &rgb);
    if (result != AVIF_RESULT_OK) {
        avifRGBImageFreePixels(&rgb);
        avifDecoderDestroy(decoder);
        free(fileData);
        return NULL;
    }

    int w = rgb.width;
    int h = rgb.height;
    unsigned char* rgba = (unsigned char*)malloc(w * h * 4);
    if (rgba) {
        for (int y = 0; y < h; y++)
            memcpy(rgba + y * w * 4, rgb.pixels + y * rgb.rowBytes, w * 4);
        *out_w = w;
        *out_h = h;
    }

    avifRGBImageFreePixels(&rgb);
    avifDecoderDestroy(decoder);
    free(fileData);

    return rgba;
}

VITREOUS_AVIF_API void avif_free_pixels(unsigned char* pixels) {
    free(pixels);
}
