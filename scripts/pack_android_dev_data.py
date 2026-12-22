#!/usr/bin/env python3
"""Package a trimmed Pioneer: Expanse data/ directory for Android (Plan Z).

Excludes desktop-only and unused directories:
  - models/cockpits (294 MB; EnableCockpit=0)
  - music/old (251 MB; legacy unused music)
  - facegen (22 MB; replaced by Expanse SVG logos)
  - Raw source mesh/art files (.obj, .dae, .gltf, .glb, .blend, .mtl, .xcf)

Mobile optimizations (all enabled by default, with opt-out flags):
  - Orphaned ship cockpit assets: excludes *_cockpit* under models/ships/
  - Music pruning: MenuC2.ogg only (menu), Docked 3.ogg only (docked), 50% of others
  - Music re-encode: 44100 Hz libvorbis -q:a 2 (~96 kbps VBR) cached in cache dir
  - Heightmaps: 2x2 box-averaged downsample (288 MB -> 72 MB)
  - galaxy_4k.png: 4096x4096 -> 1024x1024 RGBA PNG (~19.9 MB -> ~1.5 MB)
  - DDS mip-drop: lossless drop of top mip levels > 1024px (DXT1/DXT5)
  - Model PNG resize: proportional Lanczos resize > 1024px under models/
  - Pre-compiled .sgm auto-inclusion from sibling desktop pioneer repo if missing
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

EXCLUDED_DIRS = {
    "models/cockpits",
    "music/old",
    "facegen",
}

EXCLUDED_EXTS = {
    ".obj",
    ".dae",
    ".gltf",
    ".glb",
    ".blend",
    ".mtl",
    ".xcf",
    ".psd",
    ".bak",
}

EXCLUDED_NAMES = {
    ".gitignore",
    "Makefile.am",
    "listdata.txt",
    "pngfiles.txt",
}

PINNED_MUSIC = {
    "menu": {"MenuC2.ogg"},
    "docked": {"Docked 3.ogg"},
}

STORE_EXTS = {".png", ".jpg", ".jpeg", ".ogg", ".zip", ".gz"}

# Heightmap fractal types matching src/terrain/Terrain.cpp:
#   type 0 (earth, mars): <HH (w, h) + int16[w*h]
#   type 1-3 (all others): <HHdd (h, w, heightScaling, minh) + uint16[h*w]
TYPE0_HMAPS = {"earth.hmap", "mars.hmap"}


def should_exclude(rel_posix: str, name: str, ext: str) -> bool:
    for prefix in EXCLUDED_DIRS:
        if rel_posix == prefix or rel_posix.startswith(prefix + "/"):
            return True
    if rel_posix.startswith("models/ships/") and "_cockpit" in name.lower():
        return True
    if name in EXCLUDED_NAMES:
        return True
    if ext in EXCLUDED_EXTS:
        return True
    return False


def build_music_keep_set(data_dir: Path) -> set[str]:
    keep: set[str] = set()
    music_core = data_dir / "music" / "core"
    if not music_core.is_dir():
        return keep
    for cat_dir in sorted(p for p in music_core.iterdir() if p.is_dir()):
        cat = cat_dir.name
        tracks = sorted(p for p in cat_dir.iterdir() if p.is_file() and p.suffix.lower() == ".ogg")
        if not tracks:
            continue
        if cat in PINNED_MUSIC:
            pinned = [p for p in tracks if p.name in PINNED_MUSIC[cat]]
            chosen = pinned if pinned else [tracks[0]]
        else:
            chosen = tracks[::2] or [tracks[0]]
        for p in chosen:
            keep.add(p.relative_to(data_dir).as_posix())
    return keep


def downsample_hmap(src: Path, dst: Path) -> None:
    import numpy as np

    raw = src.read_bytes()
    d1, d2 = struct.unpack_from("<HH", raw, 0)
    if src.name in TYPE0_HMAPS and len(raw) == 4 + d1 * d2 * 2:
        w, h = d1, d2
        arr = np.frombuffer(raw, dtype="<i2", offset=4).reshape((h, w)).astype(np.int32)
        nh, nw = h // 2, w // 2
        ds = (arr[: nh * 2, : nw * 2].reshape(nh, 2, nw, 2).mean(axis=(1, 3))).round().astype("<i2")
        header = struct.pack("<HH", nw, nh)
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(header + ds.tobytes())
    elif len(raw) == 20 + d1 * d2 * 2:
        h, w, scale, minh = struct.unpack_from("<HHdd", raw, 0)
        arr = np.frombuffer(raw, dtype="<u2", offset=20).reshape((h, w)).astype(np.uint32)
        nh, nw = h // 2, w // 2
        ds = (arr[: nh * 2, : nw * 2].reshape(nh, 2, nw, 2).mean(axis=(1, 3))).round().astype("<u2")
        header = struct.pack("<HHdd", nh, nw, scale, minh)
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(header + ds.tobytes())
    else:
        raise ValueError(f"Unrecognized .hmap format: {src} ({len(raw)} bytes, dims=({d1},{d2}))")


def reencode_ogg(src: Path, dst: Path, quality: str = "2") -> None:
    dst.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        [
            "ffmpeg", "-y", "-v", "error",
            "-i", str(src),
            "-vn", "-c:a", "libvorbis", "-ar", "44100", "-q:a", quality,
            str(dst),
        ],
        check=True,
    )


def downsample_galaxy_png(src: Path, dst: Path, size: int = 1024) -> None:
    from PIL import Image

    dst.parent.mkdir(parents=True, exist_ok=True)
    im = Image.open(src).convert("RGBA")
    im = im.resize((size, size), Image.Resampling.LANCZOS)
    im.save(dst, format="PNG", optimize=True)


def downsample_dds_mipdrop(src: Path, dst: Path, max_dim: int = 1024) -> bool:
    """Losslessly drop top mip levels of a DXT1/DXT5 DDS until max(w, h) <= max_dim.

    Returns True if a downsampled DDS was written to dst, False if src should be kept as-is.
    """
    raw = src.read_bytes()
    if len(raw) < 128 or raw[:4] != b"DDS ":
        return False

    h, w = struct.unpack_from("<II", raw, 12)
    mips = struct.unpack_from("<I", raw, 28)[0]
    fourcc = raw[84:88]
    caps2 = struct.unpack_from("<I", raw, 112)[0]

    # Skip cubemaps, unsupported formats, already-small textures, and single-mip DDS
    if (caps2 & 0x200) or fourcc not in (b"DXT1", b"DXT5") or max(w, h) <= max_dim or mips <= 1:
        return False

    bpb = 8 if fourcc == b"DXT1" else 16
    cw, ch, rem_mips, drop_bytes = w, h, mips, 0
    while max(cw, ch) > max_dim and rem_mips > 1:
        mip_bytes = ((cw + 3) // 4) * ((ch + 3) // 4) * bpb
        drop_bytes += mip_bytes
        cw = max(1, cw // 2)
        ch = max(1, ch // 2)
        rem_mips -= 1

    new_top_bytes = ((cw + 3) // 4) * ((ch + 3) // 4) * bpb
    if drop_bytes <= 0 or 128 + drop_bytes + new_top_bytes > len(raw):
        return False

    hdr = bytearray(raw[:128])
    struct.pack_into("<I", hdr, 12, ch)
    struct.pack_into("<I", hdr, 16, cw)
    struct.pack_into("<I", hdr, 20, new_top_bytes)
    struct.pack_into("<I", hdr, 28, rem_mips)

    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(bytes(hdr) + raw[128 + drop_bytes :])
    return True


def downsample_model_png(src: Path, dst: Path, max_dim: int = 1024) -> bool:
    """Proportionally downscale PNGs under models/ so max(w, h) <= max_dim."""
    from PIL import Image

    with Image.open(src) as im:
        w, h = im.size
        if max(w, h) <= max_dim:
            return False
        scale = max_dim / float(max(w, h))
        nw = max(2, int(round((w * scale) / 2.0)) * 2)
        nh = max(2, int(round((h * scale) / 2.0)) * 2)
        resized = im.resize((nw, nh), Image.Resampling.LANCZOS)
        dst.parent.mkdir(parents=True, exist_ok=True)
        resized.save(dst, format="PNG", optimize=True)
    return True


KTX1_MAGIC = b"\xABKTX 11\xBB\r\n\x1A\n"
GL_COMPRESSED_RGBA_ASTC_6X6_KHR = 0x93B4
GL_RGBA = 0x1908


def is_dds_cubemap(src: Path) -> bool:
    try:
        hdr = src.read_bytes()[:128]
        if len(hdr) < 128 or hdr[:4] != b"DDS ":
            return False
        caps2 = struct.unpack_from("<I", hdr, 112)[0]
        return bool(caps2 & 0x200)
    except OSError:
        return False


def transcode_to_astc_ktx(src: Path, dst: Path, max_dim: int = 1024) -> bool:
    """Transcode a 2D DDS image into a full-mip KTX1 ASTC 6x6 container."""
    from PIL import Image

    if src.suffix.lower() == ".dds" and is_dds_cubemap(src):
        return False

    try:
        with Image.open(src) as raw_im:
            im = raw_im.convert("RGBA")
    except Exception:
        return False

    w, h = im.size
    if max(w, h) > max_dim:
        scale = max_dim / float(max(w, h))
        w = max(1, int(round(w * scale)))
        h = max(1, int(round(h * scale)))
        im = im.resize((w, h), Image.Resampling.LANCZOS)

    mips_payload: list[bytes] = []
    cw, ch = w, h
    with tempfile.TemporaryDirectory() as td:
        td_path = Path(td)
        level = 0
        cur_im = im
        while True:
            png_path = td_path / f"m{level}.png"
            astc_path = td_path / f"m{level}.astc"
            cur_im.save(png_path, format="PNG")
            res = subprocess.run(
                ["astcenc", "-cl", str(png_path), str(astc_path), "6x6", "-fastest", "-silent"],
                capture_output=True,
                text=True,
            )
            if res.returncode != 0 or not astc_path.exists():
                return False
            raw_astc = astc_path.read_bytes()
            if len(raw_astc) <= 16:
                return False
            mips_payload.append(raw_astc[16:])
            if cw == 1 and ch == 1:
                break
            cw = max(1, cw // 2)
            ch = max(1, ch // 2)
            cur_im = cur_im.resize((cw, ch), Image.Resampling.LANCZOS)
            level += 1

    # KTX1 header (64 bytes, little-endian)
    header = KTX1_MAGIC + struct.pack(
        "<13I",
        0x04030201,                       # endianness
        0,                                # glType (0 = compressed)
        1,                                # glTypeSize
        0,                                # glFormat (0 = compressed)
        GL_COMPRESSED_RGBA_ASTC_6X6_KHR,  # glInternalFormat
        GL_RGBA,                          # glBaseInternalFormat
        w,                                # pixelWidth
        h,                                # pixelHeight
        0,                                # pixelDepth
        0,                                # numberOfArrayElements
        1,                                # numberOfFaces
        len(mips_payload),                # numberOfMipmapLevels
        0,                                # bytesOfKeyValueData
    )
    chunks = [header]
    for payload in mips_payload:
        chunks.append(struct.pack("<I", len(payload)))
        chunks.append(payload)
        pad = (3 - ((len(payload) + 3) % 4))
        if pad:
            chunks.append(b"\x00" * pad)

    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(b"".join(chunks))
    return True


def get_cached_asset(src: Path, cache_root: Path, rel_posix: str, builder) -> Path:
    cached = cache_root / rel_posix
    if cached.exists() and cached.stat().st_mtime >= src.stat().st_mtime and cached.stat().st_size > 0:
        return cached
    builder(src, cached)
    return cached


def get_optional_cached_asset(src: Path, cache_root: Path, rel_posix: str, builder, tag: str) -> Path:
    cached = cache_root / tag / rel_posix
    if cached.exists() and cached.stat().st_mtime >= src.stat().st_mtime and cached.stat().st_size > 0:
        return cached
    if builder(src, cached):
        return cached
    return src


def main() -> int:
    parser = argparse.ArgumentParser(description="Pack trimmed data/ zip for Android.")
    parser.add_argument(
        "--data-dir",
        type=Path,
        default=Path(__file__).resolve().parent.parent / "data",
        help="Path to Pioneer data/ directory",
    )
    parser.add_argument(
        "--sgm-dir",
        type=Path,
        default=None,
        help="Fallback directory containing pre-compiled .sgm models (defaults to sibling ../pioneer/data/models)",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=Path("/tmp/pioneer-data.zip"),
        help="Output zip file path",
    )
    parser.add_argument(
        "--cache-dir",
        type=Path,
        default=Path("/tmp/pioneer-android-asset-cache"),
        help="Cache directory for downsampled/re-encoded mobile assets",
    )
    parser.add_argument("--max-texture-size", type=int, default=1024, help="Max width/height for model/texture DDS & model PNG")
    parser.add_argument("--full-music", action="store_true", help="Keep all active music tracks")
    parser.add_argument("--no-reencode-music", action="store_true", help="Skip ffmpeg OGG re-encoding")
    parser.add_argument("--no-downsample-heightmaps", action="store_true", help="Skip 2x .hmap downsampling")
    parser.add_argument("--no-downsample-galaxy", action="store_true", help="Skip galaxy_4k.png resize")
    parser.add_argument("--no-downsample-textures", action="store_true", help="Skip DDS mip-drop and model PNG resize")
    parser.add_argument("--astc", action="store_true", help="Force ASTC 6x6 KTX1 transcoding for 2D DDS (default ON when astcenc is installed)")
    parser.add_argument("--no-astc", action="store_true", help="Disable ASTC 6x6 KTX1 transcoding")
    args = parser.parse_args()

    use_astc = (not args.no_astc) and (args.astc or shutil.which("astcenc") is not None)
    if args.astc and shutil.which("astcenc") is None:
        print("ERROR: --astc requested but astcenc is not installed", file=sys.stderr)
        return 1

    data_dir = args.data_dir.resolve()
    if not data_dir.is_dir():
        print(f"ERROR: data directory not found: {data_dir}", file=sys.stderr)
        return 1

    sgm_dir = args.sgm_dir
    if sgm_dir is None:
        candidate = data_dir.parent.parent / "pioneer" / "data" / "models"
        if candidate.is_dir():
            sgm_dir = candidate
    elif not sgm_dir.is_dir():
        sgm_dir = None

    music_keep = None if args.full_music else build_music_keep_set(data_dir)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.cache_dir.mkdir(parents=True, exist_ok=True)

    file_count = 0
    sgm_count = 0
    astc_count = 0
    total_raw = 0
    saved_bytes = 0
    packed_arcnames: set[str] = set()
    tex_tag = f"tex{args.max_texture_size}"
    astc_tag = f"astc6x6_{args.max_texture_size}"

    # Pre-transcode 2D DDS textures to ASTC 6x6 KTX1 in parallel when enabled
    astc_map: dict[str, Path] = {}
    if use_astc:
        candidates: list[tuple[Path, str, Path]] = []
        for sub in ("models", "textures"):
            sub_dir = data_dir / sub
            if not sub_dir.is_dir():
                continue
            for root, dirs, files in os.walk(sub_dir):
                rel_root = Path(root).relative_to(data_dir).as_posix()
                if any(rel_root == p or rel_root.startswith(p + "/") for p in EXCLUDED_DIRS):
                    dirs[:] = []
                    continue
                for fname in files:
                    fpath = Path(root) / fname
                    ext = fpath.suffix.lower()
                    if ext != ".dds":
                        continue
                    rel_posix = fpath.relative_to(data_dir).as_posix()
                    if should_exclude(rel_posix, fname, ext):
                        continue
                    cached = args.cache_dir / astc_tag / (rel_posix + ".ktx")
                    if cached.exists() and cached.stat().st_mtime >= fpath.stat().st_mtime and cached.stat().st_size > 0:
                        astc_map[rel_posix] = cached
                    else:
                        candidates.append((fpath, rel_posix, cached))
        if candidates:
            workers = max(1, os.cpu_count() or 4)
            print(f"Transcoding {len(candidates)} DDS textures to ASTC 6x6 KTX1 ({workers} threads)...")
            def _job(item):
                s_path, rel_p, c_path = item
                ok = transcode_to_astc_ktx(s_path, c_path, args.max_texture_size)
                return rel_p, (c_path if ok else None)
            with ThreadPoolExecutor(max_workers=workers) as ex:
                for rel_p, out_p in ex.map(_job, candidates):
                    if out_p is not None:
                        astc_map[rel_p] = out_p

    with zipfile.ZipFile(args.output, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=1) as zf:
        for root, dirs, files in os.walk(data_dir):
            dirs.sort()
            files.sort()
            root_path = Path(root)
            rel_root = root_path.relative_to(data_dir).as_posix()
            if rel_root != "." and any(rel_root == p or rel_root.startswith(p + "/") for p in EXCLUDED_DIRS):
                dirs[:] = []
                continue

            for fname in files:
                fpath = root_path / fname
                rel_posix = fpath.relative_to(data_dir).as_posix()
                ext = fpath.suffix.lower()
                if should_exclude(rel_posix, fname, ext):
                    continue

                orig_size = fpath.stat().st_size
                src_to_pack = fpath
                arcname = rel_posix

                if rel_posix in astc_map:
                    src_to_pack = astc_map[rel_posix]
                    arcname = rel_posix + ".ktx"
                    astc_count += 1
                elif rel_posix.startswith("music/core/") and ext == ".ogg":
                    if music_keep is not None and rel_posix not in music_keep:
                        saved_bytes += orig_size
                        continue
                    if not args.no_reencode_music:
                        src_to_pack = get_cached_asset(fpath, args.cache_dir, rel_posix, reencode_ogg)
                elif rel_posix.startswith("heightmaps/") and ext == ".hmap" and not args.no_downsample_heightmaps:
                    src_to_pack = get_cached_asset(fpath, args.cache_dir, rel_posix, downsample_hmap)
                elif rel_posix == "galaxy_4k.png" and not args.no_downsample_galaxy:
                    src_to_pack = get_cached_asset(fpath, args.cache_dir, rel_posix, downsample_galaxy_png)
                elif not args.no_downsample_textures:
                    if (rel_posix.startswith("models/") or rel_posix.startswith("textures/")) and ext == ".dds":
                        src_to_pack = get_optional_cached_asset(
                            fpath,
                            args.cache_dir,
                            rel_posix,
                            lambda s, d, md=args.max_texture_size: downsample_dds_mipdrop(s, d, md),
                            tex_tag,
                        )
                    elif rel_posix.startswith("models/") and ext == ".png":
                        src_to_pack = get_optional_cached_asset(
                            fpath,
                            args.cache_dir,
                            rel_posix,
                            lambda s, d, md=args.max_texture_size: downsample_model_png(s, d, md),
                            tex_tag,
                        )

                packed_size = src_to_pack.stat().st_size
                saved_bytes += max(0, orig_size - packed_size)
                compress = zipfile.ZIP_STORED if ext in STORE_EXTS else zipfile.ZIP_DEFLATED
                zf.write(src_to_pack, arcname=arcname, compress_type=compress)
                packed_arcnames.add(arcname)
                file_count += 1
                total_raw += packed_size
                if ext == ".sgm":
                    sgm_count += 1

                # Auto-include matching pre-compiled .sgm from sibling desktop repo if missing in worktree
                if ext == ".model" and rel_posix.startswith("models/") and sgm_dir is not None:
                    sgm_rel = rel_posix[:-6] + ".sgm"
                    if sgm_rel not in packed_arcnames and not (data_dir / sgm_rel).exists():
                        model_sub_rel = sgm_rel[len("models/") :]
                        fallback_sgm = sgm_dir / model_sub_rel
                        if fallback_sgm.is_file() and not should_exclude(sgm_rel, fallback_sgm.name, ".sgm"):
                            zf.write(fallback_sgm, arcname=sgm_rel, compress_type=zipfile.ZIP_DEFLATED)
                            packed_arcnames.add(sgm_rel)
                            file_count += 1
                            sgm_count += 1
                            total_raw += fallback_sgm.stat().st_size

    zip_mb = args.output.stat().st_size / (1024 * 1024)
    raw_mb = total_raw / (1024 * 1024)
    print(f"Packed {file_count} files ({sgm_count} .sgm, {astc_count} ASTC .ktx; {raw_mb:.1f} MB raw -> {zip_mb:.1f} MB zip, saved {saved_bytes / (1024 * 1024):.1f} MB) to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
