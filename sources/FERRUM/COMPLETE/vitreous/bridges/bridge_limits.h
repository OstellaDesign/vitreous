/* Each returned RGBA allocation is limited to 256 MiB (64 Mi pixels).
 * Upstream storage and caller copies have separate budgets. The dimension
 * ceiling matches existing renderer callers. No exported ABI changes. */
#ifndef VITREOUS_BRIDGE_LIMITS_H
#define VITREOUS_BRIDGE_LIMITS_H
#include <stddef.h>
#define VITREOUS_BRIDGE_MAX_RGBA_BYTES ((size_t)256 * 1024 * 1024)
#define VITREOUS_BRIDGE_MAX_DIMENSION 100000
typedef struct VitreousRgbaLayout { size_t pixels, stride, bytes; } VitreousRgbaLayout;
static inline int vitreous_checked_rgba_layout(int width, int height, VitreousRgbaLayout* out)
{
    if (!out) return 0;
    out->pixels = out->stride = out->bytes = 0;
    if (width <= 0 || height <= 0 || width > VITREOUS_BRIDGE_MAX_DIMENSION ||
        height > VITREOUS_BRIDGE_MAX_DIMENSION) return 0;
    const size_t stride = (size_t)width * 4;
    if ((size_t)height > VITREOUS_BRIDGE_MAX_RGBA_BYTES / stride) return 0;
    out->stride = stride;
    out->bytes = stride * (size_t)height;
    out->pixels = out->bytes / 4;
    return 1;
}
#endif
