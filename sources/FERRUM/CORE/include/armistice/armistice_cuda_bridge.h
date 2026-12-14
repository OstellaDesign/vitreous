/*
 * ARMISTICE CUDA BRIDGE CLIENT -- shared consumer wrapper.
 *
 * Thin loader around FERRUM/ENGINES/vendor/bridges/cuda_bridge.dll.
 * The bridge itself handles Driver API lifecycle + PTX/cubin module
 * loading; this class resolves the C entry points and exposes an
 * available/deviceName API that apps hand to their status pills.
 *
 * Graceful failure: any step -- DLL missing, nvcuda.dll missing, no CUDA
 * device, cubin load failure -- flips available() to false. Apps fall
 * back to GLSL / CPU paths without any branching.
 *
 * Usage:
 *   Armistice::CudaBridge bridge;
 *   if (bridge.available()) {
 *       statusPill->setText("+CUDA (" + bridge.deviceName() + ")");
 *   }
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_CUDA_BRIDGE_H
#define ARMISTICE_CUDA_BRIDGE_H

#include <QString>

namespace Armistice {

class CudaBridge {
public:
    CudaBridge();
    ~CudaBridge();

    CudaBridge(const CudaBridge&)            = delete;
    CudaBridge& operator=(const CudaBridge&) = delete;

    /* True if DLL loaded + cubridge_init succeeded + device present. */
    bool available() const { return m_available; }

    /* Empty string when unavailable. */
    QString deviceName() const { return m_deviceName; }
    int     ccMajor()    const { return m_ccMajor; }
    int     ccMinor()    const { return m_ccMinor; }
    QString lastError()  const { return m_lastError; }

    /* Opaque handle useful to higher-level bindings (cubridge_ctx*). */
    void* context() const { return m_ctx; }

private:
    void* m_hDll = nullptr;         /* HMODULE, kept opaque to avoid windows.h in header */
    void* m_ctx  = nullptr;         /* cubridge_ctx* */
    bool  m_available = false;
    int   m_ccMajor = 0, m_ccMinor = 0;
    QString m_deviceName;
    QString m_lastError;

    /* Resolved entry points. */
    void* m_pInit     = nullptr;
    void* m_pShutdown = nullptr;
    void* m_pName     = nullptr;
    void* m_pCc       = nullptr;
    void* m_pErr      = nullptr;
};

}  // namespace Armistice

#endif
