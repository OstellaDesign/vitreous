#pragma once
#include "decode.h"
#include <memory>
inline std::unique_ptr<JxlDecoder> JxlDecoderMake(void*) {
    ++jxlFixtureDecoderCalls;
    return std::make_unique<JxlDecoder>();
}
