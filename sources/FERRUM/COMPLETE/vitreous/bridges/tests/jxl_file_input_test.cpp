#include "bridge_file_input_fixture.h"
#include "../jxl_bridge.cpp"
int main() {
    if (InputFixture::run(jxl_decode, jxl_free_pixels, jxlFixtureDecoderCalls) != 0) return 1;
    const JxlFixtureMode modes[]{JxlFixtureMode::SubscribeFailure, JxlFixtureMode::SetInputFailure,
        JxlFixtureMode::BasicInfoFailure, JxlFixtureMode::ZeroDimension, JxlFixtureMode::OversizedDimension,
        JxlFixtureMode::OversizedPixels, JxlFixtureMode::BufferSizeFailure, JxlFixtureMode::BufferSizeMismatch,
        JxlFixtureMode::SetBufferFailure, JxlFixtureMode::DuplicateInfo, JxlFixtureMode::BufferBeforeInfo,
        JxlFixtureMode::DuplicateBuffer, JxlFixtureMode::FullBeforeBuffer, JxlFixtureMode::FullWithoutInfo,
        JxlFixtureMode::ErrorAfterBuffer, JxlFixtureMode::UnexpectedSuccess};
    for (const auto mode : modes) {
        InputFixture::reset(InputFixture::Mode::Valid);
        jxlFixtureMode = mode;
        jxlFixtureDecoderCalls = jxlFixtureDestroyCalls = jxlFixtureProcessCalls = 0;
        jxlFixtureInfoCalls = jxlFixtureSizeCalls = jxlFixtureBufferCalls = 0;
        int width = 7, height = 9;
        unsigned char* pixels = jxl_decode("fixture.bin", &width, &height);
        bool ok = !pixels && width == 0 && height == 0
            && jxlFixtureDecoderCalls == 1 && jxlFixtureDestroyCalls == 1;
        if (mode == JxlFixtureMode::OversizedDimension || mode == JxlFixtureMode::OversizedPixels
            || mode == JxlFixtureMode::ZeroDimension) ok = ok && jxlFixtureSizeCalls == 0 && jxlFixtureBufferCalls == 0;
        if (mode == JxlFixtureMode::SetInputFailure || mode == JxlFixtureMode::SubscribeFailure)
            ok = ok && jxlFixtureProcessCalls == 0;
        if (mode == JxlFixtureMode::DuplicateBuffer) ok = ok && jxlFixtureBufferCalls == 1;
        if (mode == JxlFixtureMode::BufferSizeFailure || mode == JxlFixtureMode::BufferSizeMismatch)
            ok = ok && jxlFixtureBufferCalls == 0;
        jxl_free_pixels(pixels);
        if (!InputFixture::require(ok, "JXL API/event failure or oversized output must reject and destroy the decoder")) return 1;
    }
    std::cout << "PASS: JXL output bounds, status failures and event order\n";
    return 0;
}
