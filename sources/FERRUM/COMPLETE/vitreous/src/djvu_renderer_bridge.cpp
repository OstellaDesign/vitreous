/*
 * DJVU RENDERER BRIDGE -- Implementation
 *
 * AUTHOR: Star Seeker
 */

#include "djvu_renderer_bridge.h"
#include "embedded_bridge_loader.h"

#include <QDebug>

#ifdef _WIN32
#include <windows.h>
#endif

#define IDR_DJVU_BRIDGE 207
#define IDR_DJVULIBRE   209

DjvuRenderer::~DjvuRenderer() {
    resetDll();
}

void DjvuRenderer::resetDll()
{
    close();
    m_pfnOpen = nullptr;
    m_pfnClose = nullptr;
    m_pfnPageCount = nullptr;
    m_pfnRender = nullptr;
    m_pfnFree = nullptr;
#ifdef _WIN32
    if (m_dll) FreeLibrary(static_cast<HMODULE>(m_dll));
#endif
    m_dll = nullptr;
}

bool DjvuRenderer::ensureDll() {
    if (m_dll && m_pfnOpen && m_pfnClose && m_pfnPageCount &&
        m_pfnRender && m_pfnFree) {
        return true;
    }
    resetDll();

#ifdef _WIN32
    const VitreousBridge::ExtractedBundle bundle =
        VitreousBridge::extractBundle({
            {IDR_DJVU_BRIDGE, "djvu_bridge.dll"},
            {IDR_DJVULIBRE, "djvulibre.dll"},
        });
    if (!bundle) {
        qWarning().noquote() << "Vitreous DjVu bridge extraction failed:"
                             << bundle.error;
        return false;
    }

    QString loadError;
    m_dll = VitreousBridge::loadLibrarySecure(
        bundle.path("djvu_bridge.dll"), &loadError);
    if (!m_dll) {
        qWarning().noquote() << "Vitreous DjVu bridge load failed:" << loadError;
        return false;
    }

    m_pfnOpen      = (void*(*)(const char*))GetProcAddress((HMODULE)m_dll, "djvu_open");
    m_pfnClose     = (void(*)(void*))GetProcAddress((HMODULE)m_dll, "djvu_close");
    m_pfnPageCount = (int(*)(void*))GetProcAddress((HMODULE)m_dll, "djvu_page_count");
    m_pfnRender    = (unsigned char*(*)(void*, int, float, int*, int*))GetProcAddress((HMODULE)m_dll, "djvu_render_page");
    m_pfnFree      = (void(*)(unsigned char*))GetProcAddress((HMODULE)m_dll, "djvu_free_pixels");

    if (!m_pfnOpen || !m_pfnClose || !m_pfnPageCount || !m_pfnRender ||
        !m_pfnFree) {
        qWarning("Vitreous DjVu bridge is missing required exports");
        resetDll();
        return false;
    }
    return true;
#else
    return false;
#endif
}

bool DjvuRenderer::load(const QString& path) {
    if (!ensureDll()) return false;
    close();
    m_handle = m_pfnOpen(path.toUtf8().constData());
    return m_handle != nullptr;
}

void DjvuRenderer::close() {
    if (m_handle && m_pfnClose) {
        m_pfnClose(m_handle);
        m_handle = nullptr;
    }
}

int DjvuRenderer::pageCount() const {
    if (m_handle && m_pfnPageCount)
        return m_pfnPageCount(m_handle);
    return 0;
}

QImage DjvuRenderer::renderPage(int page, float zoom) {
    if (!m_handle || !m_pfnRender) return {};

    int w = 0, h = 0;
    unsigned char* pixels = m_pfnRender(m_handle, page, zoom, &w, &h);
    // QA-swarm fix (low): reject absurd dimensions from the untrusted decoder and
    // widen the stride multiply to qsizetype so w*4 cannot overflow a 32-bit int.
    if (!pixels || w <= 0 || h <= 0 || w > 100000 || h > 100000) {
        if (pixels) m_pfnFree(pixels);
        return {};
    }

    QImage img(pixels, w, h, static_cast<qsizetype>(w) * 4, QImage::Format_RGBA8888);
    QImage result = img.copy();
    m_pfnFree(pixels);

    return result;
}
