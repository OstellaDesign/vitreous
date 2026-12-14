/*
 * AVIF RENDERER BRIDGE -- AVIF decoder via embedded DLL
 */
#pragma once

#include <QPixmap>
#include <QString>

class AvifRenderer {
public:
    AvifRenderer() = default;
    ~AvifRenderer();

    QPixmap decode(const QString& path);

private:
    bool ensureDll();
    void resetDll();

    void* m_dll = nullptr;
    unsigned char* (*m_pfnDecode)(const char*, int*, int*) = nullptr;
    void (*m_pfnFree)(unsigned char*) = nullptr;
};
