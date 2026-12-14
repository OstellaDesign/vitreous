#include "bridge_memory_fixture.h"
#include <libraw/libraw.h>
#define malloc memory_fixture::allocate
#define free memory_fixture::release
#include "../raw_bridge.cpp"
#undef malloc
#undef free

static void reset() { memory_fixture::reset(); raw_fixture::reset(); }
static void reject() {
    int w = 99, h = 99;
    unsigned char* p = raw_decode("fixture.raw", &w, &h);
    CHECK(!p && w == 0 && h == 0);
    if (p) raw_free_pixels(p);
}
int main() {
    VitreousRgbaLayout layout;
    CHECK(vitreous_checked_rgba_layout(8192, 8192, &layout));
    CHECK(layout.bytes == VITREOUS_BRIDGE_MAX_RGBA_BYTES);
    CHECK(!vitreous_checked_rgba_layout(8192, 8193, &layout));
    CHECK(layout.bytes == 0 && layout.stride == 0 && layout.pixels == 0);
    CHECK(!vitreous_checked_rgba_layout(INT_MAX, 1, &layout));
    CHECK(!vitreous_checked_rgba_layout(1, 0, &layout));
    CHECK(!vitreous_checked_rgba_layout(1, 1, nullptr));
    for (int dimension : {0, -1, 32768, INT_MAX}) {
        reset(); raw_fixture::state.width = dimension; raw_fixture::state.height = dimension;
        reject(); CHECK(raw_fixture::state.unpacks == 0 && raw_fixture::state.processes == 0);
        CHECK(raw_fixture::state.makes == 0 && memory_fixture::state.allocations == 0);
    }
    reset(); raw_fixture::state.format_width = raw_fixture::state.format_height = 32768;
    reject(); CHECK(raw_fixture::state.makes == 0 && memory_fixture::state.allocations == 0);
    for (int mode = 0; mode != 5; ++mode) {
        reset(); auto& img = raw_fixture::state.image;
        if (mode == 0) img.type = 1;
        if (mode == 1) img.bits = 16;
        if (mode == 2) img.colors = 2;
        if (mode == 3) img.data_size = 5;
        if (mode == 4) img.width = img.height = 32768;
        reject(); CHECK(memory_fixture::state.allocations == 0 && raw_fixture::state.clears == 1);
    }
    reset(); raw_fixture::state.throw_process = true; reject(); CHECK(memory_fixture::state.allocations == 0);
    reset(); memory_fixture::state.deny = true; reject(); CHECK(raw_fixture::state.clears == 1);
    reset(); int w = 3, h = 3;
    CHECK(raw_decode(nullptr, &w, &h) == nullptr && w == 0 && h == 0);
    CHECK(raw_decode("fixture.raw", nullptr, &h) == nullptr && raw_fixture::state.opens == 0);
    CHECK(raw_decode("bad\xc3\x28.raw", &w, &h) == nullptr && raw_fixture::state.opens == 0);
    reset(); unsigned char* unicode = raw_decode(u8"C:/images spaced/\u96ea\u03bb.raw", &w, &h);
    CHECK(unicode && raw_fixture::state.opened_path == L"C:/images spaced/\u96ea\u03bb.raw");
    CHECK(raw_fixture::state.narrow_opens == 0);
    if (unicode) raw_free_pixels(unicode);
    reset(); unsigned char* p = raw_decode("fixture.raw", &w, &h);
    CHECK(p && w == 2 && h == 1 && memory_fixture::state.requested == 8);
    if (p) { CHECK(p[0] == 10 && p[1] == 20 && p[2] == 30 && p[3] == 255);
        CHECK(p[4] == 40 && p[5] == 50 && p[6] == 60 && p[7] == 255); raw_free_pixels(p); }
    CHECK(raw_fixture::state.clears == 1 && memory_fixture::state.frees == 1);
    reset(); raw_fixture::state.channels = 1; raw_fixture::state.image.colors = 1;
    raw_fixture::state.image.data_size = 2;
    p = raw_decode("fixture.raw", &w, &h); CHECK(p);
    if (p) { CHECK(p[0] == 10 && p[1] == 10 && p[2] == 10 && p[4] == 20); raw_free_pixels(p); }
    return memory_fixture::failures ? 1 : 0;
}
