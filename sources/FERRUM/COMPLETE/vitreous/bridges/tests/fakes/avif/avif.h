#pragma once
// Minimal decoder stub for actual-wrapper acquisition tests; no libavif code.
#include <cstdint>
#include <cstdlib>
using avifResult = int;
constexpr avifResult AVIF_RESULT_OK = 0;
constexpr int AVIF_RGB_FORMAT_RGBA = 1;
struct avifImage { std::uint32_t width = 1, height = 1; };
struct avifDecoder { avifImage* image; };
struct avifRGBImage {
    std::uint32_t width, height, depth;
    int format;
    std::uint32_t rowBytes;
    std::uint8_t* pixels;
};
inline int avifFixtureDecoderCalls = 0;
inline bool avifFixtureAllocateFailure = false;
inline int avifFixtureConversionCalls = 0;
inline int avifFixtureFreeCalls = 0;
inline int avifFixtureDestroyCalls = 0;
inline avifDecoder* avifDecoderCreate() {
    ++avifFixtureDecoderCalls;
    static avifImage image;
    static avifDecoder decoder{&image};
    return &decoder;
}
inline void avifDecoderDestroy(avifDecoder*) { ++avifFixtureDestroyCalls; }
inline avifResult avifDecoderSetIOMemory(avifDecoder*, const std::uint8_t*, std::size_t size) { return size == 4 ? 0 : 1; }
inline avifResult avifDecoderParse(avifDecoder*) { return 0; }
inline avifResult avifDecoderNextImage(avifDecoder*) { return 0; }
inline void avifRGBImageSetDefaults(avifRGBImage* rgb, const avifImage*) {
    rgb->width = rgb->height = 1; rgb->rowBytes = 4;
}
inline avifResult avifRGBImageAllocatePixels(avifRGBImage* rgb) {
    rgb->pixels = static_cast<std::uint8_t*>(std::malloc(4));
    return avifFixtureAllocateFailure || !rgb->pixels ? 1 : AVIF_RESULT_OK;
}
inline void avifRGBImageFreePixels(avifRGBImage* rgb) {
    ++avifFixtureFreeCalls; std::free(rgb->pixels); rgb->pixels = nullptr;
}
inline avifResult avifImageYUVToRGB(const avifImage*, avifRGBImage* rgb) {
    ++avifFixtureConversionCalls;
    if (!rgb->pixels) return 1;
    for (int i = 0; i < 4; ++i) rgb->pixels[i] = static_cast<std::uint8_t>(i + 1);
    return 0;
}
