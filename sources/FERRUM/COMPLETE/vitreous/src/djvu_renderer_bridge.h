/*
 * DJVU RENDERER BRIDGE -- DjVu decoder via embedded DLL
 * Multi-page document support (like PDF)
 */
#pragma once

#include <QPixmap>
#include <QString>
#include <QImage>

class DjvuRenderer {
public:
    DjvuRenderer() = default;
    ~DjvuRenderer();

    bool load(const QString& path);
    void close();
    bool isOpen() const { return m_handle != nullptr; }
    int pageCount() const;
    QImage renderPage(int page, float zoom = 150.0f);

private:
    bool ensureDll();
    void resetDll();

    void* m_dll = nullptr;
    void* m_handle = nullptr;

    void* (*m_pfnOpen)(const char*) = nullptr;
    void  (*m_pfnClose)(void*) = nullptr;
    int   (*m_pfnPageCount)(void*) = nullptr;
    unsigned char* (*m_pfnRender)(void*, int, float, int*, int*) = nullptr;
    void  (*m_pfnFree)(unsigned char*) = nullptr;
};
