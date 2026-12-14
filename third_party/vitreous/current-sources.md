# Decoder sources and notices for the Windows candidate

The versioned folders below preserve upstream notices for the current source
inputs. The candidate build receipt identifies the exact decoder DLLs embedded
in VITREOUS. [Earlier decoder notices](originals) · [Image and model header notices](header_legal) · [Qt notices](../qt/attributions)

| Source input | Included notices | Publisher source |
| --- | --- | --- |
| JasPer 4.2.9 | [JasPer notices](current/jasper-4.2.9) | [JasPer 4.2.9 release](https://github.com/jasper-software/jasper/releases/tag/version-4.2.9) |
| MuPDF 1.28.7 | [MuPDF, font, and dependency notices](current/mupdf-1.28.7) | [MuPDF 1.28.7 release](https://github.com/ArtifexSoftware/mupdf-downloads/releases/tag/1.28.7) |
| Ghostscript 10.08.1 | [Ghostscript distribution notices](current/ghostscript-10.08.1) | [Ghostscript 10.08.1 binary and matching-version source releases](https://github.com/ArtifexSoftware/ghostpdl-downloads/releases/tag/gs10081) |
| LibRaw 0.22.3 | [LibRaw notices and license terms](current/libraw-0.22.3) | [LibRaw 0.22.3 release](https://github.com/LibRaw/LibRaw/releases/tag/0.22.3) · [Source commit](https://github.com/LibRaw/LibRaw/tree/cf02d66eb5c19d4e46df7aee0582e47a4918509a) |
| libavif 1.4.2 | [libavif license](current/libavif-1.4.2) | [libavif 1.4.2 release](https://github.com/AOMediaCodec/libavif/releases/tag/v1.4.2) · [Source commit](https://github.com/AOMediaCodec/libavif/tree/c5240fc79fe5c2407e10afd35f5505ef6333ea49) |
| dav1d 1.5.5 | [dav1d license and patent notice](current/dav1d-1.5.5) | [dav1d 1.5.5 source archive](https://download.videolan.org/videolan/dav1d/1.5.5/dav1d-1.5.5.tar.xz) |
| DjVuLibre 3.5.30.1 with Debian revisions for `3.5.30.1-3` | [DjVuLibre and Debian notices](current/djvulibre-3.5.30.1-3) | [Debian source record](https://deb.debian.org/debian/pool/main/d/djvulibre/djvulibre_3.5.30.1-3.dsc) · [Original archive](https://deb.debian.org/debian/pool/main/d/djvulibre/djvulibre_3.5.30.1.orig.tar.xz) · [Debian changes](https://deb.debian.org/debian/pool/main/d/djvulibre/djvulibre_3.5.30.1-3.debian.tar.xz) |
| libjpeg-turbo bundled with Qt Base 6.12.1 | [libjpeg-turbo notices](current/libjpeg-turbo-qt-6.12.1) | [Qt Base 6.12.1 source archive](https://download.qt.io/official_releases/qt/6.12/6.12.1/submodules/qtbase-everywhere-src-6.12.1.tar.xz) |
| libjxl 0.13.0 | [JPEG XL and dependency notices](current/libjxl-0.13.0) | [libjxl 0.13.0 release](https://github.com/libjxl/libjxl/releases/tag/v0.13.0) |

The Ghostscript DLL comes from the publisher’s Windows installer on the release
page above. The MuPDF, AVIF, DjVu, RAW, and JPEG XL records identify the
source used by the local bridge builds. HEIC and HEIF use the codec provided by
Windows Imaging Component. The AVIF bridge uses dav1d for AV1 decoding. The DjVu build
applies the selected Debian changes and a local Windows JPEG type compatibility
patch. It links the libjpeg-turbo sources shipped in Qt Base 6.12.1. That archive
identifies the linked JPEG sources. The configuration header reports 3.2.0 and
the Qt attribution record lists 3.2.1. The exact built artifacts and local
build recipes are tracked with the candidate.

The JPEG XL build uses these three revisions specified by the publisher’s
[`deps.sh` at v0.13.0](https://github.com/libjxl/libjxl/blob/v0.13.0/deps.sh).

- [Brotli at `db24a98aed38a16de78cc05ca15cdd8dc2a0d92d`](https://github.com/google/brotli/tree/db24a98aed38a16de78cc05ca15cdd8dc2a0d92d)
- [Highway at `457c891775a7397bdb0376bb1031e6e027af1c48`](https://github.com/google/highway/tree/457c891775a7397bdb0376bb1031e6e027af1c48)
- [skcms at `96d9171c94b937a1b5f0293de7309ac16311b722`](https://github.com/google/skcms/tree/96d9171c94b937a1b5f0293de7309ac16311b722)
