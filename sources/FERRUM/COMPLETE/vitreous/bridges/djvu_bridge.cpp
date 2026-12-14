/* DJVU_BRIDGE -- DjVuLibre import-library wrapper; runtime is separate.
 * AUTHOR: Star Seeker */
#define DJVU_BRIDGE_EXPORTS
#include "djvu_bridge.h"
#include "bridge_limits.h"
#include "ddjvuapi.h"
#include <cmath>
#include <memory>
#include <stdlib.h>

struct DjvuState { ddjvu_context_t* ctx; ddjvu_document_t* doc; int pages; };
// DjVuLibre exposes page release as a function-like macro.
static void release_page(ddjvu_page_t* page) { ddjvu_page_release(page); }
static void handle_messages(ddjvu_context_t* ctx)
{
    while (ddjvu_message_peek(ctx)) ddjvu_message_pop(ctx);
}
DJVU_API void djvu_close(DjvuHandle handle)
{
    DjvuState* state = (DjvuState*)handle;
    if (!state) return;
    if (state->doc) ddjvu_document_release(state->doc);
    if (state->ctx) ddjvu_context_release(state->ctx);
    free(state);
}
DJVU_API DjvuHandle djvu_open(const char* path)
{
    if (!path || !*path) return NULL;
    DjvuState* state = (DjvuState*)calloc(1, sizeof(DjvuState));
    if (!state) return NULL;
    state->ctx = ddjvu_context_create("armistice");
    if (!state->ctx) { djvu_close(state); return NULL; }
    state->doc = ddjvu_document_create_by_filename_utf8(state->ctx, path, TRUE);
    if (!state->doc) { djvu_close(state); return NULL; }
    while (!ddjvu_document_decoding_done(state->doc)) {
        ddjvu_message_wait(state->ctx); handle_messages(state->ctx);
    }
    if (ddjvu_document_decoding_error(state->doc)) { djvu_close(state); return NULL; }
    state->pages = ddjvu_document_get_pagenum(state->doc);
    if (state->pages <= 0) { djvu_close(state); return NULL; }
    return state;
}
DJVU_API int djvu_page_count(DjvuHandle handle)
{
    return handle ? ((DjvuState*)handle)->pages : 0;
}
DJVU_API unsigned char* djvu_render_page(DjvuHandle handle, int page, float zoom, int* out_w, int* out_h)
{
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    DjvuState* state = (DjvuState*)handle;
    if (!state || !out_w || !out_h || page < 0 || page >= state->pages ||
        !std::isfinite(zoom) || zoom <= 0.0f) return NULL;
    using Page = std::unique_ptr<ddjvu_page_t, decltype(&release_page)>;
    using Format = std::unique_ptr<ddjvu_format_t, decltype(&ddjvu_format_release)>;
    Page pg(ddjvu_page_create_by_pageno(state->doc, page), &release_page);
    if (!pg) return NULL;
    while (!ddjvu_page_decoding_done(pg.get())) {
        ddjvu_message_wait(state->ctx); handle_messages(state->ctx);
    }
    if (ddjvu_page_decoding_error(pg.get())) return NULL;
    const int source_width = ddjvu_page_get_width(pg.get());
    const int source_height = ddjvu_page_get_height(pg.get());
    if (source_width <= 0 || source_height <= 0) return NULL;
    // Preserve the original float product / double divisor before the int cast.
    const double scaled_width = source_width * zoom / 72.0;
    const double scaled_height = source_height * zoom / 72.0;
    if (!std::isfinite(scaled_width) || !std::isfinite(scaled_height) ||
        scaled_width > VITREOUS_BRIDGE_MAX_DIMENSION || scaled_height > VITREOUS_BRIDGE_MAX_DIMENSION) return NULL;
    const int width = scaled_width < 1.0f ? 1 : (int)scaled_width;
    const int height = scaled_height < 1.0f ? 1 : (int)scaled_height;
    VitreousRgbaLayout layout;
    if (!vitreous_checked_rgba_layout(width, height, &layout)) return NULL;
    ddjvu_rect_t rect = {0, 0, (unsigned int)width, (unsigned int)height};
    unsigned int masks[3] = {0xFF0000, 0x00FF00, 0x0000FF};
    Format format(ddjvu_format_create(DDJVU_FORMAT_RGBMASK32, 3, masks), &ddjvu_format_release);
    if (!format) return NULL;
    ddjvu_format_set_row_order(format.get(), TRUE);
    unsigned char* pixels = (unsigned char*)malloc(layout.bytes);
    if (!pixels) return NULL;
    if (!ddjvu_page_render(pg.get(), DDJVU_RENDER_COLOR, &rect, &rect,
                           format.get(), (unsigned long)layout.stride, (char*)pixels)) {
        free(pixels); return NULL;
    }
    for (size_t i = 0; i < layout.pixels; ++i) pixels[i * 4 + 3] = 255;
    *out_w = width; *out_h = height;
    return pixels;
}
DJVU_API void djvu_free_pixels(unsigned char* pixels) { free(pixels); }
