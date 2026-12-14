#include "bridge_file_input_fixture.h"
#include "../avif_bridge.cpp"
int main() {
    if (InputFixture::run(avif_decode, avif_free_pixels, avifFixtureDecoderCalls) != 0) return 1;
    InputFixture::reset(InputFixture::Mode::Valid);
    avifFixtureAllocateFailure = true;
    avifFixtureConversionCalls = avifFixtureFreeCalls = avifFixtureDestroyCalls = 0;
    int width = 7, height = 9;
    unsigned char* pixels = avif_decode("fixture.bin", &width, &height);
    const bool ok = !pixels && width == 0 && height == 0 && avifFixtureConversionCalls == 0
        && avifFixtureFreeCalls == 1 && avifFixtureDestroyCalls == 1;
    avif_free_pixels(pixels);
    return InputFixture::require(ok, "AVIF allocation failure must skip conversion and clean exactly once") ? 0 : 1;
}
