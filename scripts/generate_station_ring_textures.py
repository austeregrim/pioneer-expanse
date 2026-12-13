#!/usr/bin/env python3
"""Composite per-industry orthographic artworks and structure-aligned glow maps
into the orbital station ring diffuse and glow atlases.

Preserves all exterior solar panels, trusses, and exterior residential window
bands from ring_diff.dds and ring_glow.dds, replacing only the isolated
inner-ring-under-glass UV rectangle:
  - Diffuse (2048x2048): x in [0, 1024), y in [736, 1216)
  - Glow    (1024x1024): x in [0, 512),  y in [368, 608)
"""

from pathlib import Path
import numpy as np
from PIL import Image, ImageFilter

SCRIPT_DIR = Path(__file__).resolve().parent
ARTWORK_DIR = SCRIPT_DIR / "station_ring_interiors"
STATION_DIR = SCRIPT_DIR.parent / "data" / "models" / "stations" / "orbital_station"

DIFF_W, DIFF_H = 2048, 2048
GLOW_W, GLOW_H = 1024, 1024

DX0, DY0, DX1, DY1 = 0, 736, 1024, 1216
DW, DH = DX1 - DX0, DY1 - DY0  # 1024 x 480

GX0, GY0, GX1, GY1 = 0, 368, 512, 608
GW, GH = GX1 - GX0, GY1 - GY0  # 512 x 240


def smoothstep(edge0: float, edge1: float, x: np.ndarray) -> np.ndarray:
    t = np.clip((x - edge0) / max(edge1 - edge0, 1e-6), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def gaussian_blur_arr(arr: np.ndarray, radius: float) -> np.ndarray:
    im = Image.fromarray(np.clip(arr * 255.0, 0, 255).astype(np.uint8), "L")
    blurred = im.filter(ImageFilter.GaussianBlur(radius=radius))
    return np.asarray(blurred, dtype=np.float32) / 255.0


def add_gaussian_halo(
    glow: np.ndarray, cx: float, cy: float, rx: float, ry: float, color: tuple, strength: float
) -> None:
    y0 = max(0, int(cy - ry * 3.0))
    y1 = min(glow.shape[0], int(cy + ry * 3.0) + 1)
    x0 = max(0, int(cx - rx * 3.0))
    x1 = min(glow.shape[1], int(cx + rx * 3.0) + 1)
    if x1 <= x0 or y1 <= y0:
        return
    yy, xx = np.mgrid[y0:y1, x0:x1]
    d2 = ((xx - cx) / max(rx, 0.5)) ** 2 + ((yy - cy) / max(ry, 0.5)) ** 2
    falloff = np.exp(-d2 * 1.45) * strength
    col = np.array(color, dtype=np.float32)
    glow[y0:y1, x0:x1] += falloff[..., None] * col[None, None, :]


def load_and_prepare_interior(name: str) -> Image.Image:
    src = Image.open(ARTWORK_DIR / f"{name}.png").convert("RGB")
    sw, sh = src.size
    target_aspect = DW / float(DH)  # 1024 / 480 = 2.1333...
    src_aspect = sw / float(sh)

    if src_aspect > target_aspect:
        new_w = int(round(sh * target_aspect))
        left = (sw - new_w) // 2
        src = src.crop((left, 0, left + new_w, sh))
    else:
        new_h = int(round(sw / target_aspect))
        top = (sh - new_h) // 2
        src = src.crop((0, top, sw, top + new_h))

    resized = src.resize((DW, DH), Image.LANCZOS)
    arr = np.asarray(resized, dtype=np.float32)

    # Subtle 24px crossfade at left/right sector seam so adjacent ring sectors join smoothly
    seam_w = 24
    left_edge = arr[:, :seam_w].copy()
    right_edge = arr[:, -seam_w:].copy()
    alpha = np.linspace(0.0, 0.5, seam_w, dtype=np.float32)[None, :, None]
    arr[:, :seam_w] = left_edge * (1.0 - alpha) + right_edge[:, ::-1] * alpha
    arr[:, -seam_w:] = right_edge * (1.0 - alpha[:, ::-1]) + left_edge[:, ::-1] * alpha[:, ::-1]

    out = np.clip(arr, 0, 255).astype(np.uint8)
    # 4px dark architectural steel framing along top & bottom edges
    border_col = np.array([34, 38, 44], dtype=np.uint8)
    out[:4, :] = border_col
    out[-4:, :] = border_col

    return Image.fromarray(out, "RGB")


def sample_asymmetric_anchors(
    weight_map: np.ndarray, count: int, seed: int, min_dist: float
) -> list[tuple[float, float]]:
    """Deterministically sample sparse asymmetric anchor points weighted by structural features."""
    rng = np.random.default_rng(seed)
    h, w = weight_map.shape
    flat = np.maximum(weight_map.ravel().astype(np.float64), 0.0)
    total = float(flat.sum())
    if total <= 1e-6:
        probs = np.full(h * w, 1.0 / (h * w), dtype=np.float64)
    else:
        probs = flat / total
        probs /= probs.sum()

    anchors: list[tuple[float, float]] = []
    attempts = 0
    while len(anchors) < count and attempts < count * 40:
        attempts += 1
        idx = int(rng.choice(h * w, p=probs))
        cy, cx = divmod(idx, w)
        if cx < 12 or cx > w - 12 or cy < 12 or cy > h - 12:
            continue
        if all((cx - ax) ** 2 + (cy - ay) ** 2 >= min_dist * min_dist for ax, ay in anchors):
            anchors.append((float(cx), float(cy)))
    return anchors


def build_structure_aligned_glow(name: str, interior_diff: Image.Image) -> Image.Image:
    small = interior_diff.resize((GW, GH), Image.LANCZOS)
    rgb = np.asarray(small, dtype=np.float32) / 255.0
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]

    lum = 0.2126 * r + 0.7152 * g + 0.0722 * b
    lum_blur = gaussian_blur_arr(lum, radius=5.5)
    bright = np.clip((lum - lum_blur) * 3.2, 0.0, 1.0)
    warm_mask = smoothstep(0.08, 0.28, r - b) * smoothstep(0.15, 0.45, lum)
    veg_mask = smoothstep(0.03, 0.16, g - np.maximum(r * 0.92, b)) * smoothstep(0.10, 0.35, lum)
    blue_mask = smoothstep(0.05, 0.22, b - r) * smoothstep(0.06, 0.20, b - g * 0.85)
    pavement_mask = np.clip(1.0 - veg_mask - blue_mask, 0.0, 1.0)

    glow = np.zeros((GH, GW, 3), dtype=np.float32)
    rng = np.random.default_rng({"industrial": 11, "agri": 22, "commercial": 33, "science": 44, "siphon": 55, "penal": 66}[name])

    if name == "industrial":
        # Subtle cold-white structural roof/work-apron highlights
        glow += bright[..., None] * np.array([185, 220, 255], dtype=np.float32) * 0.36
        # 11 sparse asymmetric cold-white floodlight pools anchored to bright/paved work hubs
        anchors = sample_asymmetric_anchors(bright * 0.7 + pavement_mask * 0.3, 11, seed=101, min_dist=42.0)
        for cx, cy in anchors:
            rx = float(rng.uniform(14.0, 32.0))
            ry = float(rng.uniform(11.0, 26.0))
            strength = float(rng.uniform(0.36, 0.64))
            add_gaussian_halo(glow, cx, cy, rx, ry, (210, 234, 255), strength)
            add_gaussian_halo(glow, cx, cy, 2.4, 2.4, (240, 248, 255), 0.88)
        # Subtle warm-orange furnace/smelter accents only on warmest rust/smelter hotspots
        glow += (warm_mask * bright)[..., None] * np.array([255, 132, 44], dtype=np.float32) * 0.48

    elif name == "agri":
        # Detect actual crop & greenhouse areas vs roads/canals/barns
        crop_zone = gaussian_blur_arr(np.clip(veg_mask + bright * 0.25 * (1.0 - blue_mask), 0.0, 1.0), radius=2.5)
        anchors = sample_asymmetric_anchors(crop_zone, 14, seed=202, min_dist=36.0)
        spectrum_wash = np.zeros((GH, GW, 3), dtype=np.float32)
        for i, (cx, cy) in enumerate(anchors):
            rx = float(rng.uniform(18.0, 34.0))
            ry = float(rng.uniform(14.0, 26.0))
            # Yellow-white lamp core emitting red + blue/UV horticultural spectrums over crop bays
            if i % 2 == 0:
                add_gaussian_halo(spectrum_wash, cx - 6.0, cy, rx, ry, (255, 42, 66), 0.72)
                add_gaussian_halo(spectrum_wash, cx + 6.0, cy, rx, ry, (72, 66, 255), 0.72)
            else:
                add_gaussian_halo(spectrum_wash, cx - 5.0, cy + 3.0, rx, ry, (72, 66, 255), 0.72)
                add_gaussian_halo(spectrum_wash, cx + 5.0, cy - 3.0, rx, ry, (255, 42, 66), 0.72)
            add_gaussian_halo(glow, cx, cy, 5.5, 4.5, (255, 246, 200), 0.82)
            add_gaussian_halo(glow, cx, cy, 2.0, 2.0, (255, 250, 224), 0.95)
        glow += spectrum_wash * (0.25 + 0.75 * crop_zone[..., None])
        # Sparse warm-white farmyard/bridge lights on non-vegetation hubs
        road_anchors = sample_asymmetric_anchors(pavement_mask * bright, 5, seed=203, min_dist=60.0)
        for cx, cy in road_anchors:
            add_gaussian_halo(glow, cx, cy, 12.0, 10.0, (255, 232, 185), 0.45)

    elif name == "commercial":
        # Illuminate paved plazas, pavilions & curved avenues with warm golden-white promenade pools
        plaza_weight = pavement_mask * (0.45 + 0.55 * bright)
        glow += (bright * pavement_mask)[..., None] * np.array([255, 232, 188], dtype=np.float32) * 0.34
        anchors = sample_asymmetric_anchors(plaza_weight, 12, seed=303, min_dist=38.0)
        for cx, cy in anchors:
            rx = float(rng.uniform(13.0, 28.0))
            ry = float(rng.uniform(11.0, 22.0))
            add_gaussian_halo(glow, cx, cy, rx, ry, (255, 226, 172), float(rng.uniform(0.38, 0.65)))
            add_gaussian_halo(glow, cx, cy, 2.2, 2.2, (255, 244, 214), 0.85)

    elif name == "science":
        # Highlight white/silver cleanroom roofs and geodesic domes with crisp cyan-white strips
        clean_mask = bright * (1.0 - blue_mask * 0.6)
        glow += clean_mask[..., None] * np.array([175, 235, 255], dtype=np.float32) * 0.44
        anchors = sample_asymmetric_anchors(lum * (1.0 - blue_mask * 0.5), 10, seed=404, min_dist=44.0)
        for cx, cy in anchors:
            rx = float(rng.uniform(14.0, 28.0))
            ry = float(rng.uniform(12.0, 24.0))
            add_gaussian_halo(glow, cx, cy, rx, ry, (165, 232, 255), float(rng.uniform(0.35, 0.62)))
            add_gaussian_halo(glow, cx, cy, 2.4, 2.4, (220, 248, 255), 0.88)

    elif name == "siphon":
        # Asymmetric cold-white work-apron floodlights + tiny amber/teal pressure-beacon dots
        glow += bright[..., None] * np.array([195, 228, 255], dtype=np.float32) * 0.34
        anchors = sample_asymmetric_anchors(pavement_mask * 0.6 + bright * 0.4, 10, seed=505, min_dist=44.0)
        for cx, cy in anchors:
            rx = float(rng.uniform(14.0, 30.0))
            ry = float(rng.uniform(12.0, 24.0))
            add_gaussian_halo(glow, cx, cy, rx, ry, (205, 232, 255), float(rng.uniform(0.36, 0.60)))
            add_gaussian_halo(glow, cx, cy, 2.2, 2.2, (238, 248, 255), 0.85)
        beacons = sample_asymmetric_anchors(bright, 8, seed=506, min_dist=34.0)
        for i, (cx, cy) in enumerate(beacons):
            col = (255, 172, 58) if (i % 2 == 0) else (64, 224, 210)
            add_gaussian_halo(glow, cx, cy, 3.2, 3.2, col, 0.78)

    elif name == "penal":
        # Harsh asymmetric watchtower cold-white floodlight pools + crisp red security perimeter strips
        glow += bright[..., None] * np.array([210, 232, 255], dtype=np.float32) * 0.30
        anchors = sample_asymmetric_anchors(pavement_mask, 9, seed=606, min_dist=46.0)
        for cx, cy in anchors:
            rx = float(rng.uniform(14.0, 28.0))
            ry = float(rng.uniform(12.0, 22.0))
            add_gaussian_halo(glow, cx, cy, rx, ry, (222, 240, 255), float(rng.uniform(0.40, 0.68)))
            add_gaussian_halo(glow, cx, cy, 2.2, 2.2, (245, 250, 255), 0.90)
        # Thin red perimeter security strips near top/bottom fence lines
        glow[14:17, 24:GW - 24] += np.array([255, 44, 38], dtype=np.float32) * 0.75
        glow[GH - 17:GH - 14, 24:GW - 24] += np.array([255, 44, 38], dtype=np.float32) * 0.75

    return Image.fromarray(np.clip(glow, 0, 255).astype(np.uint8), "RGB")


def main() -> None:
    base_diff = Image.open(STATION_DIR / "ring_diff.dds").convert("RGBA").resize((DIFF_W, DIFF_H), Image.LANCZOS)
    base_glow = Image.open(STATION_DIR / "ring_glow.dds").convert("RGBA").resize((GLOW_W, GLOW_H), Image.LANCZOS)

    for name in ("industrial", "agri", "commercial", "science", "siphon", "penal"):
        inner_diff = load_and_prepare_interior(name)
        inner_glow = build_structure_aligned_glow(name, inner_diff)

        out_diff = base_diff.copy()
        out_diff.paste(inner_diff.convert("RGBA"), (DX0, DY0))
        out_diff_path = STATION_DIR / f"ring_{name}_diff.png"
        out_diff.save(out_diff_path, optimize=True)

        out_glow = base_glow.copy()
        out_glow.paste(inner_glow.convert("RGBA"), (GX0, GY0))
        out_glow_path = STATION_DIR / f"ring_{name}_glow.png"
        out_glow.save(out_glow_path, optimize=True)

        print(f"Composited {out_diff_path.name} ({out_diff.size}) + {out_glow_path.name} ({out_glow.size})")


if __name__ == "__main__":
    main()
