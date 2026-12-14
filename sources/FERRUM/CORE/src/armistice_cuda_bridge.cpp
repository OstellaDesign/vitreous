#include "armistice/armistice_cuda_bridge.h"
#include "armistice/armistice_paths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <windows.h>

namespace Armistice {

namespace {

typedef struct cubridge_ctx cubridge_ctx;
typedef int  (*PFN_init)(cubridge_ctx**);
typedef void (*PFN_shutdown)(cubridge_ctx*);
typedef int  (*PFN_name)(char*, int);
typedef int  (*PFN_cc)(int*, int*);
typedef const char* (*PFN_err)(void);

/* Search order for cuda_bridge.dll:
 *   1. next to the hosting exe (static-deploy pattern -- CMake copies)
 *   2. FERRUM/ENGINES/vendor/bridges/ (dev build)
 */
QString locateBridge() {
    const QString exeDir = QCoreApplication::applicationDirPath();
    const QString nextTo = exeDir + "/cuda_bridge.dll";
    if (QFileInfo::exists(nextTo)) return nextTo;

    const QString root = Paths::armisticeRoot();
    if (root.isEmpty()) return {};
    const QString vendor = QString("%1/FERRUM/ENGINES/vendor/bridges/cuda_bridge.dll")
        .arg(root);
    if (QFileInfo::exists(vendor)) return vendor;

    return QString();
}

}  // namespace

CudaBridge::CudaBridge() {
    const QString dllPath = locateBridge();
    if (dllPath.isEmpty()) {
        m_lastError = "cuda_bridge.dll not found";
        return;
    }

    const QString absolutePath = QFileInfo(dllPath).absoluteFilePath();
    if (!QDir::isAbsolutePath(absolutePath)) {
        m_lastError = "cuda_bridge.dll path is not absolute";
        return;
    }

    HMODULE h = LoadLibraryExW(
        reinterpret_cast<LPCWSTR>(absolutePath.utf16()), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!h) {
        m_lastError = QString("LoadLibraryExW failed (err %1)").arg(GetLastError());
        return;
    }
    m_hDll = reinterpret_cast<void*>(h);

    const auto unloadAndReset = [&]() {
        if (m_hDll) FreeLibrary(reinterpret_cast<HMODULE>(m_hDll));
        m_hDll = nullptr;
        m_ctx = nullptr;
        m_available = false;
        m_pInit = m_pShutdown = m_pName = m_pCc = m_pErr = nullptr;
    };

    m_pInit     = reinterpret_cast<void*>(GetProcAddress(h, "cubridge_init"));
    m_pShutdown = reinterpret_cast<void*>(GetProcAddress(h, "cubridge_shutdown"));
    m_pName     = reinterpret_cast<void*>(GetProcAddress(h, "cubridge_device_name"));
    m_pCc       = reinterpret_cast<void*>(GetProcAddress(h, "cubridge_compute_capability"));
    m_pErr      = reinterpret_cast<void*>(GetProcAddress(h, "cubridge_last_error"));

    if (!m_pInit || !m_pShutdown || !m_pName || !m_pCc || !m_pErr) {
        m_lastError = "cuda_bridge symbol resolution failed";
        unloadAndReset();
        return;
    }

    cubridge_ctx* ctx = nullptr;
    const int rc = reinterpret_cast<PFN_init>(m_pInit)(&ctx);
    if (rc != 0 || !ctx) {
        const char* err = reinterpret_cast<PFN_err>(m_pErr)();
        m_lastError = QString("cubridge_init -> %1 (%2)")
            .arg(rc).arg(err ? err : "unknown");
        if (ctx) reinterpret_cast<PFN_shutdown>(m_pShutdown)(ctx);
        unloadAndReset();
        return;
    }
    m_ctx = ctx;

    char name[256] = {0};
    const int nameRc = reinterpret_cast<PFN_name>(m_pName)(name, sizeof(name));
    if (nameRc != 0) {
        const char* err = reinterpret_cast<PFN_err>(m_pErr)();
        m_lastError = QString("cubridge_device_name -> %1 (%2)")
            .arg(nameRc).arg(err ? err : "unknown");
        reinterpret_cast<PFN_shutdown>(m_pShutdown)(ctx);
        unloadAndReset();
        return;
    }
    m_deviceName = QString::fromLatin1(name);

    int mj = 0, mn = 0;
    const int ccRc = reinterpret_cast<PFN_cc>(m_pCc)(&mj, &mn);
    if (ccRc != 0) {
        const char* err = reinterpret_cast<PFN_err>(m_pErr)();
        m_lastError = QString("cubridge_compute_capability -> %1 (%2)")
            .arg(ccRc).arg(err ? err : "unknown");
        reinterpret_cast<PFN_shutdown>(m_pShutdown)(ctx);
        unloadAndReset();
        return;
    }
    m_ccMajor = mj;
    m_ccMinor = mn;

    m_available = true;
}

CudaBridge::~CudaBridge() {
    if (m_ctx && m_pShutdown) {
        reinterpret_cast<PFN_shutdown>(m_pShutdown)(static_cast<cubridge_ctx*>(m_ctx));
    }
    if (m_hDll) {
        FreeLibrary(reinterpret_cast<HMODULE>(m_hDll));
    }
    m_ctx = nullptr;
    m_hDll = nullptr;
    m_available = false;
}

}  // namespace Armistice
