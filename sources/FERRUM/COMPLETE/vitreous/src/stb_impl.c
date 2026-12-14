/*
 * STB_IMPL -- Pure C implementation file for stb_image and qoi
 * Isolated from C++/Qt headers to avoid macro conflicts.
 *
 * AUTHOR: Star Seeker
 */

#ifdef _MSC_VER
#pragma warning(push)
/* Third-party single-header implementations: keep their known MSVC
 * conversion/CRT diagnostics local instead of muting product sources. */
#pragma warning(disable: 4267 4996)
#endif

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#define QOI_IMPLEMENTATION
#include <qoi.h>

#ifdef _MSC_VER
#pragma warning(pop)
#endif
