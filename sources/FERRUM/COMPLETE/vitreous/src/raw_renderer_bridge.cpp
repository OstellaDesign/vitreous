/*
 * RAW RENDERER BRIDGE -- Implementation
 * Extracts and verifies embedded raw_bridge.dll, then loads it with a
 * restricted dependency search.
 *
 * AUTHOR: Star Seeker
 */

#include "raw_renderer_bridge.h"
#include "embedded_bridge_loader.h"

#include <QDebug>

#ifdef _WIN32
#include <windows.h>
#endif

// Resource ID for embedded raw_bridge.dll (defined in vitreous.rc)
#define IDR_RAW_BRIDGE 204

RawRenderer::~RawRenderer() {
    resetDll();
}

void RawRenderer::resetDll()
{
    m_pfnDecode = nullptr;
    m_pfnFree = nullptr;
#ifdef _WIN32
    if (m_dll) FreeLibrary(static_cast<HMODULE>(m_dll));
#endif
    m_dll = nullptr;
}

bool RawRenderer::ensureDll() {
    if (m_dll && m_pfnDecode && m_pfnFree) return true;
    resetDll();

#ifdef _WIN32
    const VitreousBridge::ExtractedBundle bundle =
        VitreousBridge::extractBundle({{IDR_RAW_BRIDGE, "raw_bridge.dll"}});
    if (!bundle) {
        qWarning().noquote() << "Vitreous RAW bridge extraction failed:"
                             << bundle.error;
        return false;
    }

    QString loadError;
    m_dll = VitreousBridge::loadLibrarySecure(
        bundle.path("raw_bridge.dll"), &loadError);
    if (!m_dll) {
        qWarning().noquote() << "Vitreous RAW bridge load failed:" << loadError;
        return false;
    }

    m_pfnDecode = (unsigned char*(*)(const char*, int*, int*))
                  GetProcAddress((HMODULE)m_dll, "raw_decode");
    m_pfnFree = (void(*)(unsigned char*))
                GetProcAddress((HMODULE)m_dll, "raw_free_pixels");

    if (!m_pfnDecode || !m_pfnFree) {
        qWarning("Vitreous RAW bridge is missing required exports");
        resetDll();
        return false;
    }
    return true;
#else
    return false;
#endif
}

QImage RawRenderer::decode(const QString& path) {
    if (!ensureDll()) return {};

    int w = 0, h = 0;
    unsigned char* pixels = m_pfnDecode(path.toUtf8().constData(), &w, &h);
    // QA-swarm fix (low): reject absurd dimensions from the untrusted decoder and
    // widen the stride multiply to qsizetype so w*4 cannot overflow a 32-bit int.
    if (!pixels || w <= 0 || h <= 0 || w > 100000 || h > 100000 || qint64(w) * h > 64 * 1024 * 1024) {
        if (pixels) m_pfnFree(pixels);
        return {};
    }

    QImage img(pixels, w, h, static_cast<qsizetype>(w) * 4, QImage::Format_RGBA8888);
    QImage result = img.copy();
    m_pfnFree(pixels);

    return result;
}
