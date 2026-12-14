/*
 * RAW RENDERER BRIDGE -- Camera RAW decoder via embedded DLL
 * Handles CR2, NEF, ARW, DNG, RAF, ORF, RW2, PEF, etc.
 */
#pragma once

#include <QPixmap>
#include <QString>

class RawRenderer {
public:
    RawRenderer() = default;
    ~RawRenderer();

    QPixmap decode(const QString& path);

private:
    bool ensureDll();
    void resetDll();

    void* m_dll = nullptr;
    unsigned char* (*m_pfnDecode)(const char*, int*, int*) = nullptr;
    void (*m_pfnFree)(unsigned char*) = nullptr;
};
