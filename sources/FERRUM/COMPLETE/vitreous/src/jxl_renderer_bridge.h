/*
 * JXL RENDERER BRIDGE -- JPEG XL decoder via embedded DLL
 */
#pragma once

#include <QPixmap>
#include <QString>

class JxlRenderer {
public:
    JxlRenderer() = default;
    ~JxlRenderer();

    QPixmap decode(const QString& path);

private:
    bool ensureDll();
    void resetDll();

    void* m_dll = nullptr;
    unsigned char* (*m_pfnDecode)(const char*, int*, int*) = nullptr;
    void (*m_pfnFree)(unsigned char*) = nullptr;
};
