/*
 * STB LOADER -- Fallback image loading via single-header libraries
 * Handles formats Qt6 plugins don't cover: HDR, PSD, QOI, EXR, PCX, PIC
 *
 * Implementation note: stb_image and qoi implementations are in stb_impl.c
 * (pure C, isolated from Qt). tinyexr implementation is here (C++ required).
 *
 * AUTHOR: Star Seeker
 */

// Qt headers FIRST -- before any vendor headers that may define conflicting macros
#include "stb_loader.h"
#include <QFileInfo>
#include <QSet>
#include <cmath>
#include <cstdlib>
#include <cstring>

#ifdef _MSC_VER
#pragma warning(push)
/* TinyEXR pulls third-party stb implementation code into this translation
 * unit. Scope its known diagnostics to the vendor includes only. */
#pragma warning(disable: 4267 4996)
#endif

// TinyEXR: C++ header, needs implementation here (not in the C file)
#define TINYEXR_USE_MINIZ (0)
#define TINYEXR_USE_STB_ZLIB (1)
#define TINYEXR_IMPLEMENTATION
#include <tinyexr.h>

// stb_image and qoi: declarations only (implementation in stb_impl.c)
#include <stb_image.h>
#include <qoi.h>

#ifdef _MSC_VER
#pragma warning(pop)
#endif

// ---------------------------------------------------------------------------
//  HDR tone mapping (Reinhard) -- converts float HDR to 8-bit
// ---------------------------------------------------------------------------
static QImage toneMapHdr(float *data, int w, int h, int channels) {
    QImage img(w, h, QImage::Format_RGB888);
    float exposure = 1.0f;
    for (int y = 0; y < h; y++) {
        uchar *scanline = img.scanLine(y);
        for (int x = 0; x < w; x++) {
            int idx = (y * w + x) * channels;
            for (int c = 0; c < 3; c++) {
                float v = data[idx + c] * exposure;
                v = v / (1.0f + v);          // Reinhard
                v = powf(v, 1.0f / 2.2f);    // gamma
                scanline[x * 3 + c] = (uchar)(fminf(v * 255.0f, 255.0f));
            }
        }
    }
    return img;
}

// ---------------------------------------------------------------------------
//  Public API
// ---------------------------------------------------------------------------

QPixmap StbLoader::load(const QString &path) {
    QFileInfo fi(path);
    QString ext = fi.suffix().toLower();

    // --- HDR (Radiance) ---
    if (ext == "hdr") {
        int w, h, channels;
        float *data = stbi_loadf(path.toUtf8().constData(), &w, &h, &channels, 0);
        if (data) {
            QImage img = toneMapHdr(data, w, h, channels);
            stbi_image_free(data);
            return QPixmap::fromImage(img);
        }
    }

    // --- QOI ---
    if (ext == "qoi") {
        qoi_desc desc;
        void *data = qoi_read(path.toUtf8().constData(), &desc, 4);
        if (data) {
            QImage img((const uchar *)data, desc.width, desc.height,
                       desc.width * 4, QImage::Format_RGBA8888);
            QPixmap pix = QPixmap::fromImage(img.copy());
            free(data);
            return pix;
        }
    }

    // --- EXR (OpenEXR via tinyexr) ---
    if (ext == "exr") {
        float *rgba = nullptr;
        int w, h;
        const char *err = nullptr;
        int ret = LoadEXR(&rgba, &w, &h, path.toUtf8().constData(), &err);
        if (ret == TINYEXR_SUCCESS && rgba) {
            QImage img = toneMapHdr(rgba, w, h, 4);
            free(rgba);
            return QPixmap::fromImage(img);
        }
        if (err) FreeEXRErrorMessage(err);
    }

    // --- PSD, PIC, PCX (stb_image) ---
    if (ext == "psd" || ext == "pic" || ext == "pcx") {
        int w, h, channels;
        unsigned char *data = stbi_load(path.toUtf8().constData(), &w, &h, &channels, 4);
        if (data) {
            QImage img(data, w, h, w * 4, QImage::Format_RGBA8888);
            QPixmap pix = QPixmap::fromImage(img.copy());
            stbi_image_free(data);
            return pix;
        }
    }

    // --- Generic stb_image fallback ---
    {
        int w, h, channels;
        unsigned char *data = stbi_load(path.toUtf8().constData(), &w, &h, &channels, 4);
        if (data) {
            QImage img(data, w, h, w * 4, QImage::Format_RGBA8888);
            QPixmap pix = QPixmap::fromImage(img.copy());
            stbi_image_free(data);
            return pix;
        }
    }

    return {};
}

bool StbLoader::canHandle(const QString &ext) {
    static const QSet<QString> exts = {
        "hdr", "psd", "pic", "pcx", "qoi", "exr"
    };
    return exts.contains(ext.toLower());
}
