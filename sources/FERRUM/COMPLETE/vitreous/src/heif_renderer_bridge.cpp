#include "heif_renderer_bridge.h"

#ifdef _WIN32
#include "../bridges/bridge_limits.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QImage>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mferror.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace {

using Microsoft::WRL::ComPtr;

class ComApartment {
public:
    ComApartment() : status(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ComApartment() { if (SUCCEEDED(status)) CoUninitialize(); }

    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;

    const HRESULT status;
};

QString codecHelp()
{
    return QStringLiteral("HEIC needs Windows' HEIF Image Extensions and HEVC Video Extensions. Check the Microsoft Store for any missing extension.");
}

QImage fail(QString* error, const QString& message, HRESULT code = S_OK)
{
    if (error) *error = message;
    if (FAILED(code)) {
        qWarning().noquote() << "Windows HEIF decoder:" << message
                             << QStringLiteral("(0x%1)").arg(static_cast<quint32>(code), 8, 16, QLatin1Char('0'));
    }
    return {};
}

QImage decodeFailure(QString* error, HRESULT code)
{
    if (code == WINCODEC_ERR_COMPONENTNOTFOUND || code == REGDB_E_CLASSNOTREG ||
        code == MF_E_TOPO_CODEC_NOT_FOUND) {
        return fail(error, codecHelp(), code);
    }
    if (code == WINCODEC_ERR_BADHEADER || code == WINCODEC_ERR_BADIMAGE ||
        code == WINCODEC_ERR_UNKNOWNIMAGEFORMAT) {
        return fail(error, QStringLiteral("Windows could not read this HEIC or HEIF file."), code);
    }
    return fail(error, QStringLiteral("Windows could not decode this HEIC or HEIF image. Check the file and the HEIF and HEVC extensions."), code);
}

QString windowsPath(const QString& path)
{
    QString name = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    if (name.size() >= MAX_PATH && !name.startsWith(QStringLiteral("\\\\?\\"))) {
        if (name.startsWith(QStringLiteral("\\\\"))) {
            return QStringLiteral("\\\\?\\UNC\\") + name.mid(2);
        }
        name.prepend(QStringLiteral("\\\\?\\"));
    }
    return name;
}

WICBitmapTransformOptions frameOrientation(IWICBitmapFrameDecode* frame)
{
    ComPtr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(reader.GetAddressOf()))) {
        return WICBitmapTransformRotate0;
    }

    PROPVARIANT value{};
    const HRESULT result = reader->GetMetadataByName(L"/heif/{ushort=1}", &value);
    const auto orientation = SUCCEEDED(result) && value.vt == VT_UI2 ? value.uiVal : 1;
    PropVariantClear(&value);

    switch (orientation) {
    case 2: return WICBitmapTransformFlipHorizontal;
    case 3: return WICBitmapTransformRotate180;
    case 4: return WICBitmapTransformFlipVertical;
    case 5: return static_cast<WICBitmapTransformOptions>(WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal);
    case 6: return WICBitmapTransformRotate90;
    case 7: return static_cast<WICBitmapTransformOptions>(WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal);
    case 8: return WICBitmapTransformRotate270;
    default: return WICBitmapTransformRotate0;
    }
}

HRESULT transformBitmap(IWICImagingFactory* factory, ComPtr<IWICBitmapSource>& bitmap,
                        WICBitmapTransformOptions orientation, int maximumEdge, QSize& size)
{
    if (orientation != WICBitmapTransformRotate0) {
        ComPtr<IWICBitmapFlipRotator> rotated;
        HRESULT hr = factory->CreateBitmapFlipRotator(rotated.GetAddressOf());
        if (SUCCEEDED(hr)) hr = rotated->Initialize(bitmap.Get(), orientation);
        if (FAILED(hr)) return hr;
        bitmap = rotated;
    }

    UINT width = 0;
    UINT height = 0;
    HRESULT hr = bitmap->GetSize(&width, &height);
    if (FAILED(hr)) return hr;
    size = QSize(static_cast<int>(width), static_cast<int>(height));
    if (maximumEdge <= 0 || qMax(size.width(), size.height()) <= maximumEdge) return S_OK;

    size.scale(maximumEdge, maximumEdge, Qt::KeepAspectRatio);
    size = size.expandedTo(QSize(1, 1));
    ComPtr<IWICBitmapScaler> scaled;
    hr = factory->CreateBitmapScaler(scaled.GetAddressOf());
    if (SUCCEEDED(hr)) {
        hr = scaled->Initialize(bitmap.Get(), static_cast<UINT>(size.width()),
                                static_cast<UINT>(size.height()), WICBitmapInterpolationModeFant);
    }
    if (SUCCEEDED(hr)) bitmap = scaled;
    return hr;
}

void applyFrameAlpha(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame,
                     UINT width, UINT height, WICBitmapTransformOptions orientation,
                     int maximumEdge, QImage& image)
{
    // The Windows HEIF decoder may expose color and alpha as separate planes.
    ComPtr<IWICBitmapSourceTransform> source;
    GUID format = GUID_WICPixelFormat8bppAlpha;
    if (FAILED(frame->QueryInterface(IID_PPV_ARGS(source.GetAddressOf()))) ||
        FAILED(source->GetClosestPixelFormat(&format)) || format != GUID_WICPixelFormat8bppAlpha) {
        return;
    }

    QImage alpha(static_cast<int>(width), static_cast<int>(height), QImage::Format_Alpha8);
    if (alpha.isNull() ||
        FAILED(source->CopyPixels(nullptr, width, height, &format, WICBitmapTransformRotate0,
                                  static_cast<UINT>(alpha.bytesPerLine()),
                                  static_cast<UINT>(alpha.sizeInBytes()), alpha.bits()))) {
        return;
    }

    QImage transformed;
    if (orientation != WICBitmapTransformRotate0 || alpha.size() != image.size()) {
        ComPtr<IWICBitmap> plane;
        // Treat coverage as grayscale to give it the same geometry as color.
        if (FAILED(factory->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat8bppGray,
                                                   static_cast<UINT>(alpha.bytesPerLine()),
                                                   static_cast<UINT>(alpha.sizeInBytes()), alpha.bits(),
                                                   plane.GetAddressOf()))) {
            return;
        }
        ComPtr<IWICBitmapSource> bitmap = plane;
        QSize transformedSize;
        if (FAILED(transformBitmap(factory, bitmap, orientation, maximumEdge, transformedSize)) ||
            transformedSize != image.size()) {
            return;
        }
        transformed = QImage(transformedSize, QImage::Format_Alpha8);
        if (transformed.isNull() ||
            FAILED(bitmap->CopyPixels(nullptr, static_cast<UINT>(transformed.bytesPerLine()),
                                      static_cast<UINT>(transformed.sizeInBytes()), transformed.bits()))) {
            return;
        }
    }

    const QImage& mask = transformed.isNull() ? alpha : transformed;
    for (int y = 0; y < image.height(); ++y) {
        auto* pixels = reinterpret_cast<QRgb*>(image.scanLine(y));
        const auto* coverage = mask.constScanLine(y);
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = pixels[x];
            pixels[x] = qRgba(qRed(pixel), qGreen(pixel), qBlue(pixel), coverage[x]);
        }
    }
}

} // namespace
#endif

QPixmap HeifRenderer::decode(const QString& path, QString* error)
{
    return QPixmap::fromImage(decodeImage(path, error));
}

QImage HeifRenderer::decodeImage(const QString& path, QString* error, int maximumEdge)
{
    if (error) error->clear();
#ifdef _WIN32
    constexpr ULONGLONG maxEncodedSize = 256ULL * 1024 * 1024;
    if (path.isEmpty() || !QFileInfo(path).isFile()) {
        return fail(error, QStringLiteral("Could not open this HEIC or HEIF file."));
    }

    const ComApartment apartment;
    // A host that already chose a COM apartment can still use its own apartment.
    if (FAILED(apartment.status) && apartment.status != RPC_E_CHANGED_MODE) {
        return fail(error, QStringLiteral("Could not start Windows Imaging Component."), apartment.status);
    }
    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(hr)) return fail(error, QStringLiteral("Could not start Windows Imaging Component."), hr);

    ComPtr<IWICStream> stream;
    hr = factory->CreateStream(stream.GetAddressOf());
    if (SUCCEEDED(hr)) {
        const QString name = windowsPath(path);
        hr = stream->InitializeFromFilename(reinterpret_cast<LPCWSTR>(name.utf16()), GENERIC_READ);
    }
    if (FAILED(hr)) return fail(error, QStringLiteral("Could not open this HEIC or HEIF file."), hr);

    STATSTG fileInfo{};
    hr = stream->Stat(&fileInfo, STATFLAG_NONAME);
    if (FAILED(hr) || fileInfo.cbSize.QuadPart == 0 || fileInfo.cbSize.QuadPart > maxEncodedSize) {
        return fail(error, QStringLiteral("The HEIC or HEIF file is empty or exceeds the supported file size."), hr);
    }

    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapDecoderInfo> decoderInfo;
    CLSID installedClass{};
    hr = factory->CreateDecoder(GUID_ContainerFormatHeif, &GUID_VendorMicrosoft, decoder.GetAddressOf());
    if (SUCCEEDED(hr)) hr = decoder->GetDecoderInfo(decoderInfo.GetAddressOf());
    if (SUCCEEDED(hr)) hr = decoderInfo->GetCLSID(&installedClass);
    if (FAILED(hr) || installedClass != CLSID_WICHeifDecoder) return fail(error, codecHelp(), hr);

    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->Initialize(stream.Get(), WICDecodeMetadataCacheOnDemand);
    if (SUCCEEDED(hr)) hr = decoder->GetFrame(0, frame.GetAddressOf());
    if (FAILED(hr)) return decodeFailure(error, hr);

    UINT width = 0;
    UINT height = 0;
    VitreousRgbaLayout layout{};
    hr = frame->GetSize(&width, &height);
    if (FAILED(hr)) return decodeFailure(error, hr);
    if (width > VITREOUS_BRIDGE_MAX_DIMENSION || height > VITREOUS_BRIDGE_MAX_DIMENSION ||
        !vitreous_checked_rgba_layout(static_cast<int>(width), static_cast<int>(height), &layout)) {
        return fail(error, QStringLiteral("The HEIC or HEIF image exceeds the supported dimensions."));
    }
    // Windows' 32-bit BGRA matches Qt's straight-alpha ARGB32 layout on x64.
    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(converter.GetAddressOf());
    if (SUCCEEDED(hr)) {
        hr = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                                   nullptr, 0.0, WICBitmapPaletteTypeCustom);
    }
    if (FAILED(hr)) return decodeFailure(error, hr);

    ComPtr<IWICBitmapSource> bitmap = converter;
    const WICBitmapTransformOptions orientation = frameOrientation(frame.Get());
    QSize outputSize;
    hr = transformBitmap(factory.Get(), bitmap, orientation, maximumEdge, outputSize);
    if (FAILED(hr)) return decodeFailure(error, hr);

    QImage image(outputSize, QImage::Format_ARGB32);
    if (image.isNull()) return fail(error, QStringLiteral("Could not allocate the HEIC or HEIF image."));
    hr = bitmap->CopyPixels(nullptr, static_cast<UINT>(image.bytesPerLine()),
                            static_cast<UINT>(image.sizeInBytes()), image.bits());
    if (FAILED(hr)) return decodeFailure(error, hr);
    applyFrameAlpha(factory.Get(), frame.Get(), width, height, orientation, maximumEdge, image);
    return image;
#else
    Q_UNUSED(path);
    Q_UNUSED(maximumEdge);
    if (error) *error = QStringLiteral("The HEIC and HEIF image loader requires Windows.");
    return {};
#endif
}
