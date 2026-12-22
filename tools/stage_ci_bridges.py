"""Stage decoder DLLs from the pinned Windows release for a source build."""

import argparse
import ctypes
import hashlib
from pathlib import Path
import re


RELEASE = "v0.1.5"
RELEASE_SHA256 = "124e10a0630906112cb51c5a611c66749a9189db947455bbb904820c43605046"
MANIFEST = (
    Path(__file__).resolve().parents[1]
    / "sources/FERRUM/COMPLETE/vitreous/vitreous.rc"
)


def decoder_resources(executable):
    entries = []
    for line in MANIFEST.read_text(encoding="utf-8").splitlines():
        entry = re.fullmatch(r'(\d+)\s+RCDATA\s+"([a-z0-9_]+\.dll)"', line)
        if entry is None:
            raise ValueError(f"Unexpected decoder resource entry in {MANIFEST}: {line}")
        entries.append((int(entry[1]), entry[2]))
    ids = {identifier for identifier, _ in entries}
    names = {name for _, name in entries}
    release_ids = {201, 202, 203, 204, 205, 207, 208, 209}
    if ids != release_ids or len(entries) != len(release_ids) or len(names) != len(entries):
        raise ValueError("The decoder resource manifest differs from the pinned release")

    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.LoadLibraryExW.argtypes = [ctypes.c_wchar_p, ctypes.c_void_p, ctypes.c_uint32]
    kernel.LoadLibraryExW.restype = ctypes.c_void_p
    kernel.FindResourceW.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p]
    kernel.FindResourceW.restype = ctypes.c_void_p
    kernel.LoadResource.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    kernel.LoadResource.restype = ctypes.c_void_p
    kernel.LockResource.argtypes = [ctypes.c_void_p]
    kernel.LockResource.restype = ctypes.c_void_p
    kernel.SizeofResource.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    kernel.SizeofResource.restype = ctypes.c_uint32
    kernel.FreeLibrary.argtypes = [ctypes.c_void_p]

    # LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE | LOAD_LIBRARY_AS_IMAGE_RESOURCE
    module = kernel.LoadLibraryExW(str(executable), None, 0x40 | 0x20)
    if not module:
        raise ctypes.WinError(ctypes.get_last_error())
    resources = {}
    try:
        for identifier, name in entries:
            resource = kernel.FindResourceW(module, identifier, 10)  # RT_RCDATA
            loaded = kernel.LoadResource(module, resource) if resource else None
            pointer = kernel.LockResource(loaded) if loaded else None
            size = kernel.SizeofResource(module, resource) if resource else 0
            if not pointer or not size:
                raise ValueError(f"Missing or empty release resource {identifier} ({name})")
            data = ctypes.string_at(pointer, size)
            if not data.startswith(b"MZ"):
                raise ValueError(f"Missing MZ header in release resource {identifier} ({name})")
            resources[name] = data
    finally:
        kernel.FreeLibrary(module)
    return resources


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path, help=f"Downloaded {RELEASE} vitreous.exe")
    parser.add_argument("output", type=Path, help="New directory for the extracted DLLs")
    args = parser.parse_args()

    executable = args.executable.resolve(strict=True)
    with executable.open("rb") as source:
        digest = hashlib.file_digest(source, "sha256").hexdigest()
    if digest != RELEASE_SHA256:
        parser.error(f"{executable.name} does not match the {RELEASE} SHA-256 checksum")
    print(f"Verified VITREOUS {RELEASE} SHA-256 {digest}")

    resources = decoder_resources(executable)
    args.output.mkdir(parents=True)
    for name, data in resources.items():
        (args.output / name).write_bytes(data)
        print(f"Staged {name} ({len(data):,} bytes)")


if __name__ == "__main__":
    main()
