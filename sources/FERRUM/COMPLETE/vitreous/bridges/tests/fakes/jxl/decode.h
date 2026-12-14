#pragma once
// Minimal decoder stub for actual-wrapper acquisition tests; no libjxl code.
#include <cstddef>
#include <cstdint>
enum JxlDecoderStatus { JXL_DEC_SUCCESS = 0, JXL_DEC_ERROR = 1,
    JXL_DEC_BASIC_INFO = 2, JXL_DEC_NEED_IMAGE_OUT_BUFFER = 4, JXL_DEC_FULL_IMAGE = 8 };
constexpr int JXL_TYPE_UINT8 = 1, JXL_NATIVE_ENDIAN = 0;
struct JxlPixelFormat { std::uint32_t num_channels; int data_type, endianness; std::size_t align; };
struct JxlBasicInfo { std::uint32_t xsize, ysize; };
enum class JxlFixtureMode { Normal, SubscribeFailure, SetInputFailure, BasicInfoFailure,
    ZeroDimension, OversizedDimension, OversizedPixels, BufferSizeFailure,
    BufferSizeMismatch, SetBufferFailure, DuplicateInfo, BufferBeforeInfo,
    DuplicateBuffer, FullBeforeBuffer, FullWithoutInfo, ErrorAfterBuffer, UnexpectedSuccess };
inline JxlFixtureMode jxlFixtureMode = JxlFixtureMode::Normal;
inline int jxlFixtureDecoderCalls = 0;
inline int jxlFixtureDestroyCalls = 0, jxlFixtureProcessCalls = 0;
inline int jxlFixtureInfoCalls = 0, jxlFixtureSizeCalls = 0, jxlFixtureBufferCalls = 0;
struct JxlDecoder { int phase = 0; ~JxlDecoder() { ++jxlFixtureDestroyCalls; } };
inline JxlDecoderStatus JxlDecoderSubscribeEvents(JxlDecoder*, int) {
    return jxlFixtureMode == JxlFixtureMode::SubscribeFailure ? JXL_DEC_ERROR : JXL_DEC_SUCCESS;
}
inline JxlDecoderStatus JxlDecoderSetInput(JxlDecoder*, const std::uint8_t*, std::size_t) {
    return jxlFixtureMode == JxlFixtureMode::SetInputFailure ? JXL_DEC_ERROR : JXL_DEC_SUCCESS;
}
inline void JxlDecoderCloseInput(JxlDecoder*) {}
inline JxlDecoderStatus JxlDecoderProcessInput(JxlDecoder* decoder) {
    ++jxlFixtureProcessCalls;
    const int phase = decoder->phase++;
    if (phase == 0 && jxlFixtureMode == JxlFixtureMode::BufferBeforeInfo) return JXL_DEC_NEED_IMAGE_OUT_BUFFER;
    if (phase == 0 && jxlFixtureMode == JxlFixtureMode::FullWithoutInfo) return JXL_DEC_FULL_IMAGE;
    if (phase == 1 && jxlFixtureMode == JxlFixtureMode::DuplicateInfo) return JXL_DEC_BASIC_INFO;
    if (phase == 1 && jxlFixtureMode == JxlFixtureMode::FullBeforeBuffer) return JXL_DEC_FULL_IMAGE;
    if (phase == 2 && jxlFixtureMode == JxlFixtureMode::DuplicateBuffer) return JXL_DEC_NEED_IMAGE_OUT_BUFFER;
    if (phase == 2 && jxlFixtureMode == JxlFixtureMode::ErrorAfterBuffer) return JXL_DEC_ERROR;
    if (phase == 2 && jxlFixtureMode == JxlFixtureMode::UnexpectedSuccess) return JXL_DEC_SUCCESS;
    const JxlDecoderStatus sequence[]{JXL_DEC_BASIC_INFO, JXL_DEC_NEED_IMAGE_OUT_BUFFER, JXL_DEC_FULL_IMAGE};
    return phase < 3 ? sequence[phase] : JXL_DEC_ERROR;
}
inline JxlDecoderStatus JxlDecoderGetBasicInfo(JxlDecoder*, JxlBasicInfo* info) {
    ++jxlFixtureInfoCalls;
    if (jxlFixtureMode == JxlFixtureMode::BasicInfoFailure) return JXL_DEC_ERROR;
    info->xsize = info->ysize = 1;
    if (jxlFixtureMode == JxlFixtureMode::ZeroDimension) info->xsize = 0;
    if (jxlFixtureMode == JxlFixtureMode::OversizedDimension) info->xsize = UINT32_MAX;
    if (jxlFixtureMode == JxlFixtureMode::OversizedPixels) info->xsize = info->ysize = 10000;
    return JXL_DEC_SUCCESS;
}
inline JxlDecoderStatus JxlDecoderImageOutBufferSize(JxlDecoder*, const JxlPixelFormat*, std::size_t* size) {
    ++jxlFixtureSizeCalls;
    if (jxlFixtureMode == JxlFixtureMode::BufferSizeFailure) return JXL_DEC_ERROR; // Deliberately leaves size untouched.
    *size = jxlFixtureMode == JxlFixtureMode::BufferSizeMismatch ? SIZE_MAX : 4;
    return JXL_DEC_SUCCESS;
}
inline JxlDecoderStatus JxlDecoderSetImageOutBuffer(JxlDecoder*, const JxlPixelFormat*, void* output, std::size_t size) {
    ++jxlFixtureBufferCalls;
    if (jxlFixtureMode == JxlFixtureMode::SetBufferFailure) return JXL_DEC_ERROR;
    if (size != 4) return JXL_DEC_ERROR;
    for (int i = 0; i < 4; ++i) static_cast<std::uint8_t*>(output)[i] = static_cast<std::uint8_t>(i + 1);
    return JXL_DEC_SUCCESS;
}
