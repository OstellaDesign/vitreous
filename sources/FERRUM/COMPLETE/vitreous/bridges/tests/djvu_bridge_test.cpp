#include "bridge_memory_fixture.h"
#include <ddjvuapi.h>
#define malloc memory_fixture::allocate
#define free memory_fixture::release
#include "../djvu_bridge.cpp"
#undef malloc
#undef free
static void reset() { memory_fixture::reset(); djvu_fixture::reset(); }
static void reject(DjvuHandle doc, float dpi = 72.0f) {
    int w = 99, h = 99; unsigned char* p = djvu_render_page(doc, 0, dpi, &w, &h);
    CHECK(!p && w == 0 && h == 0); if (p) djvu_free_pixels(p);
}
int main() {
    for (float dpi : {0.0f, -1.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        reset(); DjvuHandle doc = djvu_open("fixture.djvu"); CHECK(doc);
        reject(doc, dpi); CHECK(djvu_fixture::state.page_creates == 0 && memory_fixture::state.allocations == 0); djvu_close(doc);
    }
    for (int dimension : {0, -1, 32768, INT_MAX}) {
        reset(); djvu_fixture::state.width = dimension; djvu_fixture::state.height = dimension;
        DjvuHandle doc = djvu_open("fixture.djvu"); reject(doc, 150.0f);
        CHECK(djvu_fixture::state.formats == 0 && djvu_fixture::state.renders == 0 && memory_fixture::state.allocations == 0);
        CHECK(djvu_fixture::state.page_releases == 1); djvu_close(doc);
    }
    reset(); DjvuHandle doc = djvu_open("fixture.djvu");
    reject(doc, std::numeric_limits<float>::max()); CHECK(memory_fixture::state.allocations == 0); djvu_close(doc);
    reset(); djvu_fixture::state.page_error = true; doc = djvu_open("fixture.djvu"); reject(doc);
    CHECK(djvu_fixture::state.formats == 0 && djvu_fixture::state.page_releases == 1); djvu_close(doc);
    reset(); djvu_fixture::state.null_format = true; doc = djvu_open("fixture.djvu"); reject(doc);
    CHECK(memory_fixture::state.allocations == 0 && djvu_fixture::state.renders == 0 && djvu_fixture::state.page_releases == 1); djvu_close(doc);
    reset(); memory_fixture::state.deny = true; doc = djvu_open("fixture.djvu"); reject(doc);
    CHECK(djvu_fixture::state.renders == 0 && djvu_fixture::state.format_releases == 1 && djvu_fixture::state.page_releases == 1); djvu_close(doc);
    reset(); djvu_fixture::state.render_error = true; doc = djvu_open("fixture.djvu"); reject(doc);
    CHECK(memory_fixture::state.allocations == 1 && memory_fixture::state.frees == 1);
    CHECK(djvu_fixture::state.format_releases == 1 && djvu_fixture::state.page_releases == 1); djvu_close(doc);
    reset(); djvu_fixture::state.document_error = true; CHECK(!djvu_open("fixture.djvu"));
    CHECK(djvu_fixture::state.context_releases == 1 && djvu_fixture::state.document_releases == 1);
    reset(); djvu_fixture::state.null_context = true; CHECK(!djvu_open("fixture.djvu")); CHECK(djvu_fixture::state.documents == 0);
    reset(); CHECK(!djvu_open(nullptr)); CHECK(!djvu_open("")); CHECK(djvu_fixture::state.contexts == 0);
    doc = djvu_open("fixture.djvu"); int w = 3, h = 3;
    CHECK(!djvu_render_page(doc, 0, 72, nullptr, &h) && h == 0);
    CHECK(!djvu_render_page(doc, -1, 72, &w, &h) && w == 0 && h == 0);
    CHECK(djvu_fixture::state.page_creates == 0); djvu_close(doc);
    reset(); doc = djvu_open("fixture.djvu"); unsigned char* p = djvu_render_page(doc, 0, 72, &w, &h);
    CHECK(p && w == 2 && h == 1 && memory_fixture::state.requested == 8);
    if (p) { CHECK(p[0] == 10 && p[1] == 20 && p[2] == 30 && p[3] == 255 && p[7] == 255); djvu_free_pixels(p); }
    CHECK(djvu_fixture::state.format_releases == 1 && djvu_fixture::state.page_releases == 1);
    djvu_close(doc); CHECK(djvu_fixture::state.context_releases == 1 && djvu_fixture::state.document_releases == 1);
    reset(); djvu_fixture::state.width = 7; djvu_fixture::state.height = 3;
    doc = djvu_open("fixture.djvu"); p = djvu_render_page(doc, 0, 150, &w, &h);
    CHECK(p && w == 14 && h == 6); // Original truncation of 14.583... and 6.25.
    if (p) djvu_free_pixels(p);
    djvu_close(doc);
    return memory_fixture::failures ? 1 : 0;
}
