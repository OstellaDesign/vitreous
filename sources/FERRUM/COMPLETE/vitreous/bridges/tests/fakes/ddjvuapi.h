#pragma once
#include <cstddef>
#define TRUE 1
struct ddjvu_context_t {};
struct ddjvu_document_t {};
struct ddjvu_page_t {};
struct ddjvu_format_t {};
struct ddjvu_message_t {};
struct ddjvu_rect_t { int x, y; unsigned int w, h; };
enum { DDJVU_FORMAT_RGBMASK32 = 0, DDJVU_RENDER_COLOR = 0 };
namespace djvu_fixture {
struct State {
    int width = 2, height = 1, pages = 1;
    bool null_context = false, null_document = false, null_page = false, null_format = false;
    bool document_error = false, page_error = false, render_error = false;
    int contexts = 0, documents = 0, page_creates = 0, formats = 0, renders = 0;
    int context_releases = 0, document_releases = 0, page_releases = 0, format_releases = 0;
};
inline State state;
inline ddjvu_context_t context;
inline ddjvu_document_t document;
inline ddjvu_page_t page;
inline ddjvu_format_t format;
inline void reset() { state = State{}; }
}
inline ddjvu_context_t* ddjvu_context_create(const char*) {
    ++djvu_fixture::state.contexts; return djvu_fixture::state.null_context ? nullptr : &djvu_fixture::context;
}
inline void ddjvu_context_release(ddjvu_context_t*) { ++djvu_fixture::state.context_releases; }
inline ddjvu_document_t* ddjvu_document_create_by_filename_utf8(ddjvu_context_t*, const char*, int) {
    ++djvu_fixture::state.documents; return djvu_fixture::state.null_document ? nullptr : &djvu_fixture::document;
}
inline void fixture_document_release(ddjvu_document_t*) { ++djvu_fixture::state.document_releases; }
#define ddjvu_document_release(document) fixture_document_release(document)
inline int ddjvu_document_decoding_done(ddjvu_document_t*) { return 1; }
inline int ddjvu_document_decoding_error(ddjvu_document_t*) { return djvu_fixture::state.document_error; }
inline int ddjvu_document_get_pagenum(ddjvu_document_t*) { return djvu_fixture::state.pages; }
inline const ddjvu_message_t* ddjvu_message_peek(ddjvu_context_t*) { return nullptr; }
inline const ddjvu_message_t* ddjvu_message_wait(ddjvu_context_t*) { return nullptr; }
inline void ddjvu_message_pop(ddjvu_context_t*) {}
inline ddjvu_page_t* ddjvu_page_create_by_pageno(ddjvu_document_t*, int) {
    ++djvu_fixture::state.page_creates; return djvu_fixture::state.null_page ? nullptr : &djvu_fixture::page;
}
// Mirror the real header's function-like release macro.
inline void fixture_page_release(ddjvu_page_t*) { ++djvu_fixture::state.page_releases; }
#define ddjvu_page_release(page) fixture_page_release(page)
inline int ddjvu_page_decoding_done(ddjvu_page_t*) { return 1; }
inline int ddjvu_page_decoding_error(ddjvu_page_t*) { return djvu_fixture::state.page_error; }
inline int ddjvu_page_get_width(ddjvu_page_t*) { return djvu_fixture::state.width; }
inline int ddjvu_page_get_height(ddjvu_page_t*) { return djvu_fixture::state.height; }
inline ddjvu_format_t* ddjvu_format_create(int, int count, unsigned int* masks) {
    ++djvu_fixture::state.formats;
    if (count != 3 || masks[0] != 0xFF0000 || masks[1] != 0x00FF00 || masks[2] != 0x0000FF) return nullptr;
    return djvu_fixture::state.null_format ? nullptr : &djvu_fixture::format;
}
inline void ddjvu_format_release(ddjvu_format_t*) { ++djvu_fixture::state.format_releases; }
inline void ddjvu_format_set_row_order(ddjvu_format_t*, int) {}
inline int ddjvu_page_render(ddjvu_page_t*, int, const ddjvu_rect_t*, const ddjvu_rect_t* rect,
                             const ddjvu_format_t*, unsigned long stride, char* bytes) {
    ++djvu_fixture::state.renders;
    if (djvu_fixture::state.render_error) return 0;
    if (rect->w > 16 || rect->h > 16 || stride != rect->w * 4) return 0;
    for (size_t y = 0; y < rect->h; ++y) for (size_t x = 0; x < rect->w; ++x) {
        const size_t i = y * stride + x * 4;
        bytes[i] = 10; bytes[i + 1] = 20; bytes[i + 2] = 30; bytes[i + 3] = 0;
    }
    return 1;
}
