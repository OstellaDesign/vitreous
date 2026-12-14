#pragma once
#include <windows.h>
#include <string>
#define LIBRAW_SUCCESS 0
#define LIBRAW_IMAGE_BITMAP 2
struct libraw_processed_image_t {
    int type; unsigned short height, width, colors, bits;
    unsigned int data_size; unsigned char data[64];
};
namespace raw_fixture {
struct State {
    int width = 2, height = 1, format_width = 2, format_height = 1, channels = 3, bits = 8;
    int open_error = 0, unpack_error = 0, process_error = 0;
    int opens = 0, narrow_opens = 0, unpacks = 0, processes = 0, makes = 0, clears = 0;
    std::wstring opened_path;
    bool null_image = false, throw_process = false;
    libraw_processed_image_t image{LIBRAW_IMAGE_BITMAP, 1, 2, 3, 8, 6, {10, 20, 30, 40, 50, 60}};
};
inline State state;
inline void reset() { state = State{}; }
}
class LibRaw {
public:
    struct {
        struct { int width = 0, height = 0; } sizes;
        struct { int use_auto_wb = 0, output_bps = 0, output_color = 0, no_auto_bright = 0; float bright = 0; } params;
    } imgdata;
    int open_file(const char*) { ++raw_fixture::state.narrow_opens; return -1; }
    int open_file(const wchar_t* path) {
        raw_fixture::state.opened_path = path;
        ++raw_fixture::state.opens; imgdata.sizes.width = raw_fixture::state.width;
        imgdata.sizes.height = raw_fixture::state.height; return raw_fixture::state.open_error;
    }
    int unpack() { ++raw_fixture::state.unpacks; return raw_fixture::state.unpack_error; }
    int dcraw_process() {
        ++raw_fixture::state.processes;
        if (raw_fixture::state.throw_process) throw 1;
        return raw_fixture::state.process_error;
    }
    void get_mem_image_format(int* w, int* h, int* c, int* b) {
        *w = raw_fixture::state.format_width; *h = raw_fixture::state.format_height;
        *c = raw_fixture::state.channels; *b = raw_fixture::state.bits;
    }
    libraw_processed_image_t* dcraw_make_mem_image(int* = nullptr) {
        ++raw_fixture::state.makes;
        return raw_fixture::state.null_image ? nullptr : &raw_fixture::state.image;
    }
    static void dcraw_clear_mem(libraw_processed_image_t*) { ++raw_fixture::state.clears; }
};
