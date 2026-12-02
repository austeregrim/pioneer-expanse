#!/usr/bin/env python3
"""Generate seamless 1024x1024 linear RGBA PBR detail maps for planetary terrain.

Outputs:
  - data/textures/terrain_regolith.png (soil, gravel, pebbles & dry ground micro-detail)
  - data/textures/terrain_cliff.png    (stratified bedrock, vertical fractures & crags)

Channel layout (linear RGBA):
  R, G : Tangent-space Normal X, Y ([-1, 1] -> [0, 255])
  B    : Crisp albedo / crevice AO modulation (128 = neutral)
  A    : Cavity / roughness mask
"""

from pathlib import Path
import numpy as np
from PIL import Image


def periodic_fbm(size: int, octaves: list[tuple[float, float]], rng: np.random.Generator,
                 aniso_y: float = 1.0) -> np.ndarray:
    """Synthesize seamless periodic 2D FBM using band-limited FFT noise."""
    fy = np.fft.fftfreq(size, d=1.0 / size) * aniso_y
    fx = np.fft.fftfreq(size, d=1.0 / size)
    KX, KY = np.meshgrid(fx, fy, indexing="xy")
    K = np.sqrt(KX ** 2 + KY ** 2)

    height = np.zeros((size, size), dtype=np.float64)
    for freq, amp in octaves:
        phase = rng.uniform(0.0, 2.0 * np.pi, size=(size, size))
        re = rng.normal(0.0, 1.0, size=(size, size))
        im = rng.normal(0.0, 1.0, size=(size, size))
        spec = (re + 1j * im) * np.exp(1j * phase)
        band = np.exp(-0.5 * ((K - freq) / max(1.0, freq * 0.45)) ** 2)
        band[0, 0] = 0.0
        layer = np.fft.ifft2(spec * band).real
        std = np.std(layer)
        if std > 1e-8:
            layer /= std
        height += amp * layer
    return height


def periodic_voronoi(size: int, num_cells: int, rng: np.random.Generator,
                     y_squash: float = 1.0) -> tuple[np.ndarray, np.ndarray]:
    """Return seamless toroidal (F1, F2 - F1) normalized fields for pebbles/fractures."""
    pts = rng.uniform(0.0, 1.0, size=(num_cells, 2))
    coords = np.linspace(0.0, 1.0, size, endpoint=False)
    gx, gy = np.meshgrid(coords, coords, indexing="xy")

    d1 = np.full((size, size), 10.0, dtype=np.float64)
    d2 = np.full((size, size), 10.0, dtype=np.float64)

    for px, py in pts:
        dx = np.abs(gx - px)
        dx = np.minimum(dx, 1.0 - dx)
        dy = np.abs(gy - py)
        dy = np.minimum(dy, 1.0 - dy) * y_squash
        dist = np.sqrt(dx * dx + dy * dy)
        mask1 = dist < d1
        d2 = np.where(mask1, d1, np.minimum(d2, dist))
        d1 = np.where(mask1, dist, d1)

    scale = np.sqrt(num_cells)
    f1 = np.clip(d1 * scale * 1.35, 0.0, 1.0)
    edge = np.clip((d2 - d1) * scale * 1.55, 0.0, 1.0)
    return f1, edge


def periodic_straight_voronoi(size: int, num_cells: int, rng: np.random.Generator,
                              micro_warp_x: np.ndarray, micro_warp_y: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Return seamless toroidal (F1, F2 - F1, cell_id) with near-zero warp for crisp straight-edged ice slabs."""
    pts = rng.uniform(0.0, 1.0, size=(num_cells, 2))
    coords = np.linspace(0.0, 1.0, size, endpoint=False)
    gx, gy = np.meshgrid(coords, coords, indexing="xy")
    gx_w = np.mod(gx + micro_warp_x, 1.0)
    gy_w = np.mod(gy + micro_warp_y, 1.0)

    d1 = np.full((size, size), 10.0, dtype=np.float64)
    d2 = np.full((size, size), 10.0, dtype=np.float64)
    cell_id = np.zeros((size, size), dtype=np.int32)

    for idx, (px, py) in enumerate(pts):
        dx = np.abs(gx_w - px)
        dx = np.minimum(dx, 1.0 - dx)
        dy = np.abs(gy_w - py)
        dy = np.minimum(dy, 1.0 - dy)
        dist = np.sqrt(dx * dx + dy * dy)
        mask1 = dist < d1
        d2 = np.where(mask1, d1, np.minimum(d2, dist))
        cell_id = np.where(mask1, idx, cell_id)
        d1 = np.where(mask1, dist, d1)

    scale = np.sqrt(num_cells)
    f1 = np.clip(d1 * scale * 1.35, 0.0, 1.0)
    edge = np.clip((d2 - d1) * scale * 1.55, 0.0, 1.0)
    return f1, edge, cell_id


def periodic_straight_lines(size: int, num_lines: int, rng: np.random.Generator,
                            micro_warp: np.ndarray, width: float) -> np.ndarray:
    """Draw seamless toroidal straight stress fractures using coprime integer slopes."""
    slopes = [(1, 0), (0, 1), (1, 1), (1, -1), (2, 1), (1, 2), (2, -1), (1, -2), (3, 1), (1, -3), (3, -2), (2, 3)]
    coords = np.linspace(0.0, 1.0, size, endpoint=False)
    gx, gy = np.meshgrid(coords, coords, indexing="xy")
    out = np.zeros((size, size), dtype=np.float64)
    for _ in range(num_lines):
        dx, dy = slopes[int(rng.integers(0, len(slopes)))]
        off = float(rng.uniform(0.0, 1.0))
        norm = np.hypot(dx, dy)
        phase = np.mod(dx * gx + dy * gy + off + micro_warp * norm, 1.0)
        d = np.abs(phase - 0.5) / norm
        line = np.exp(-((d / width) ** 1.75))
        out = np.maximum(out, line)
    return out


def periodic_warped_voronoi(size: int, num_cells: int, rng: np.random.Generator,
                            warp_x: np.ndarray, warp_y: np.ndarray,
                            y_squash: float = 1.0) -> tuple[np.ndarray, np.ndarray]:
    """Return domain-warped seamless toroidal (F1, F2 - F1) fields for organic ice fractures."""
    pts = rng.uniform(0.0, 1.0, size=(num_cells, 2))
    coords = np.linspace(0.0, 1.0, size, endpoint=False)
    gx, gy = np.meshgrid(coords, coords, indexing="xy")
    gx_w = np.mod(gx + warp_x, 1.0)
    gy_w = np.mod(gy + warp_y, 1.0)

    d1 = np.full((size, size), 10.0, dtype=np.float64)
    d2 = np.full((size, size), 10.0, dtype=np.float64)

    for px, py in pts:
        dx = np.abs(gx_w - px)
        dx = np.minimum(dx, 1.0 - dx)
        dy = np.abs(gy_w - py)
        dy = np.minimum(dy, 1.0 - dy) * y_squash
        dist = np.sqrt(dx * dx + dy * dy)
        mask1 = dist < d1
        d2 = np.where(mask1, d1, np.minimum(d2, dist))
        d1 = np.where(mask1, dist, d1)

    scale = np.sqrt(num_cells)
    f1 = np.clip(d1 * scale * 1.35, 0.0, 1.0)
    edge = np.clip((d2 - d1) * scale * 1.55, 0.0, 1.0)
    return f1, edge


def periodic_straight_voronoi(size: int, num_cells: int, rng: np.random.Generator,
                              micro_warp_x: np.ndarray, micro_warp_y: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Return seamless toroidal (F1, F2 - F1, cell_id) with near-zero warp for crisp straight-edged ice slabs."""
    pts = rng.uniform(0.0, 1.0, size=(num_cells, 2))
    coords = np.linspace(0.0, 1.0, size, endpoint=False)
    gx, gy = np.meshgrid(coords, coords, indexing="xy")
    gx_w = np.mod(gx + micro_warp_x, 1.0)
    gy_w = np.mod(gy + micro_warp_y, 1.0)

    d1 = np.full((size, size), 10.0, dtype=np.float64)
    d2 = np.full((size, size), 10.0, dtype=np.float64)
    cell_id = np.zeros((size, size), dtype=np.int32)

    for idx, (px, py) in enumerate(pts):
        dx = np.abs(gx_w - px)
        dx = np.minimum(dx, 1.0 - dx)
        dy = np.abs(gy_w - py)
        dy = np.minimum(dy, 1.0 - dy)
        dist = np.sqrt(dx * dx + dy * dy)
        mask1 = dist < d1
        d2 = np.where(mask1, d1, np.minimum(d2, dist))
        cell_id = np.where(mask1, idx, cell_id)
        d1 = np.where(mask1, dist, d1)

    scale = np.sqrt(num_cells)
    f1 = np.clip(d1 * scale * 1.35, 0.0, 1.0)
    edge = np.clip((d2 - d1) * scale * 1.55, 0.0, 1.0)
    return f1, edge, cell_id


def periodic_straight_lines(size: int, num_lines: int, rng: np.random.Generator,
                            micro_warp: np.ndarray, width: float) -> np.ndarray:
    """Draw seamless toroidal straight stress fractures using coprime integer slopes."""
    slopes = [(1, 0), (0, 1), (1, 1), (1, -1), (2, 1), (1, 2), (2, -1), (1, -2), (3, 1), (1, -3), (3, -2), (2, 3)]
    coords = np.linspace(0.0, 1.0, size, endpoint=False)
    gx, gy = np.meshgrid(coords, coords, indexing="xy")
    out = np.zeros((size, size), dtype=np.float64)
    for _ in range(num_lines):
        dx, dy = slopes[int(rng.integers(0, len(slopes)))]
        off = float(rng.uniform(0.0, 1.0))
        norm = np.hypot(dx, dy)
        phase = np.mod(dx * gx + dy * gy + off + micro_warp * norm, 1.0)
        d = np.abs(phase - 0.5) / norm
        line = np.exp(-((d / width) ** 1.75))
        out = np.maximum(out, line)
    return out


def height_to_normal_xy(height: np.ndarray, strength: float) -> tuple[np.ndarray, np.ndarray]:
    """Compute seamless tangent-space normal X, Y encoded in [0, 255]."""
    dx = (np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)) * 0.5 * strength
    dy = (np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)) * 0.5 * strength
    nx = -dx
    ny = -dy
    nz = np.ones_like(height)
    inv_len = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz)
    nx *= inv_len
    ny *= inv_len
    r = np.clip(np.round((nx * 0.5 + 0.5) * 255.0), 0, 255).astype(np.uint8)
    g = np.clip(np.round((ny * 0.5 + 0.5) * 255.0), 0, 255).astype(np.uint8)
    return r, g


def build_regolith(size: int = 1024) -> Image.Image:
    rng = np.random.default_rng(2026112501)

    clods = periodic_fbm(size, [(4, 0.42), (9, 0.34), (20, 0.24), (42, 0.16)], rng)
    grit = periodic_fbm(size, [(68, 0.42), (120, 0.32), (195, 0.20)], rng)

    f1_med, edge_med = periodic_voronoi(size, 110, rng)
    f1_sm, edge_sm = periodic_voronoi(size, 320, rng)
    _, cracks = periodic_voronoi(size, 42, rng)

    # Rounded gravel pebbles, soil clods, and dry-earth crack crevices
    pebble_med = np.clip(1.0 - f1_med, 0.0, 1.0) ** 1.25 * (edge_med * edge_med * (3.0 - 2.0 * edge_med))
    pebble_sm = np.clip(1.0 - f1_sm, 0.0, 1.0) ** 1.35 * (edge_sm * edge_sm * (3.0 - 2.0 * edge_sm))
    crack_carve = np.clip(1.0 - (cracks / 0.18), 0.0, 1.0) ** 1.6

    height = (
        0.48 * clods
        + 0.28 * grit
        + 0.58 * (pebble_med * 2.0 - 0.45)
        + 0.36 * (pebble_sm * 2.0 - 0.45)
        - 0.65 * crack_carve
    )
    height = (height - np.mean(height)) / (np.std(height) + 1e-8)

    r, g = height_to_normal_xy(height, strength=1.35)

    # High-contrast albedo modulation centered cleanly near 0.5 (B std ~ 40-45 / 255)
    crevice = 0.60 * (edge_med ** 0.55) + 0.40 * (edge_sm ** 0.55)
    albedo = (
        0.50
        + 0.18 * np.tanh(clods * 0.85)
        + 0.12 * np.tanh(grit * 0.80)
        + 0.26 * (pebble_med - 0.20)
        + 0.16 * (pebble_sm - 0.18)
        + 0.14 * (crevice - 0.65)
        - 0.22 * crack_carve
    )
    albedo += 0.50 - np.mean(albedo)
    b = np.clip(np.round(albedo * 255.0), 24, 240).astype(np.uint8)

    cavity = np.clip(
        0.18 + 0.58 * crevice + 0.24 * (0.5 + 0.5 * np.tanh(clods)) - 0.35 * crack_carve,
        0.15,
        1.0,
    )
    a = np.clip(np.round(cavity * 255.0), 0, 255).astype(np.uint8)

    return Image.fromarray(np.stack([r, g, b, a], axis=-1), mode="RGBA")


def build_cliff(size: int = 1024) -> Image.Image:
    rng = np.random.default_rng(2026112502)

    # Organic fractured angular bedrock with zero periodic sine banding
    crag = periodic_fbm(size, [(3, 0.44), (7, 0.36), (16, 0.26), (36, 0.18), (78, 0.12)], rng)
    rock_detail = periodic_fbm(size, [(52, 0.38), (110, 0.28), (190, 0.18)], rng)
    f1_lg, crack_lg = periodic_voronoi(size, 44, rng, y_squash=0.92)
    f1_sm, crack_sm = periodic_voronoi(size, 165, rng, y_squash=0.96)

    facet_lg = np.clip(1.0 - f1_lg, 0.0, 1.0) ** 1.15 * (crack_lg ** 0.55)
    fractures = 0.58 * (crack_lg ** 0.52) + 0.42 * (crack_sm ** 0.58)
    height = 0.52 * crag + 0.22 * rock_detail + 0.44 * (fractures * 2.0 - 1.0) + 0.28 * (facet_lg * 2.0 - 0.5)
    height = (height - np.mean(height)) / (np.std(height) + 1e-8)

    r, g = height_to_normal_xy(height, strength=1.25)

    albedo = (
        0.50
        + 0.20 * np.tanh(crag * 0.85)
        + 0.11 * np.tanh(rock_detail * 0.75)
        + 0.20 * (facet_lg - 0.22)
        + 0.26 * (fractures - 0.64)
    )
    albedo += 0.50 - np.mean(albedo)
    b = np.clip(np.round(albedo * 255.0), 22, 238).astype(np.uint8)

    cavity = np.clip(0.16 + 0.64 * fractures + 0.20 * (0.5 + 0.5 * np.tanh(crag)), 0.15, 1.0)
    a = np.clip(np.round(cavity * 255.0), 0, 255).astype(np.uint8)

    return Image.fromarray(np.stack([r, g, b, a], axis=-1), mode="RGBA")


def build_ice(size: int = 1024) -> Image.Image:
    """Synthesize seamless 1024x1024 RGBA glass-smooth ice slabs, smooth crack SDF & swirling internal frost clouds."""
    rng = np.random.default_rng(2026120204)

    mw_x = periodic_fbm(size, [(4, 0.55), (11, 0.35), (26, 0.10)], rng) * 0.0038
    mw_y = periodic_fbm(size, [(4, 0.55), (11, 0.35), (26, 0.10)], rng) * 0.0038

    _, edge_lg, cid_lg = periodic_straight_voronoi(size, 9, rng, mw_x, mw_y)
    _, edge_med, cid_med = periodic_straight_voronoi(size, 24, rng, mw_x * 0.80, mw_y * 0.80)

    # Smooth crack Signed Distance Field (SDF): 0.0 on crack centerline, 1.0 far from crack.
    # A wide SDF ramp eliminates mipmap/ray-march aliasing and zebra-striping.
    d_lg = np.clip(edge_lg / 0.14, 0.0, 1.0)
    d_med = np.clip((edge_med / 0.14) * 1.25 + 0.04, 0.0, 1.0)
    crack_sdf = np.minimum(d_lg, d_med)
    b = np.clip(np.round(crack_sdf * 255.0), 0, 255).astype(np.uint8)

    # Glass-smooth mirror slab interiors with crisp localized fracture-lip V-grooves
    lip = np.exp(-((edge_lg / 0.009) ** 1.7)) + 0.45 * np.exp(-((edge_med / 0.011) ** 1.8))
    glaze = periodic_fbm(size, [(2, 0.40), (4, 0.20)], rng) * 0.10
    ice_height = glaze - 0.36 * lip
    ice_height = (ice_height - np.mean(ice_height)) / (np.std(ice_height) + 1e-8)

    dx_h = (np.roll(ice_height, -1, axis=1) - np.roll(ice_height, 1, axis=1)) * 0.5 * 0.24
    dy_h = (np.roll(ice_height, -1, axis=0) - np.roll(ice_height, 1, axis=0)) * 0.5 * 0.24

    tilt_lg_x = rng.uniform(-0.018, 0.018, size=9)
    tilt_lg_y = rng.uniform(-0.018, 0.018, size=9)
    tilt_med_x = rng.uniform(-0.009, 0.009, size=24)
    tilt_med_y = rng.uniform(-0.009, 0.009, size=24)
    slab_tx = tilt_lg_x[cid_lg] + tilt_med_x[cid_med]
    slab_ty = tilt_lg_y[cid_lg] + tilt_med_y[cid_med]
    for _ in range(2):
        slab_tx = (slab_tx + np.roll(slab_tx, 1, 0) + np.roll(slab_tx, -1, 0) + np.roll(slab_tx, 1, 1) + np.roll(slab_tx, -1, 1)) * 0.2
        slab_ty = (slab_ty + np.roll(slab_ty, 1, 0) + np.roll(slab_ty, -1, 0) + np.roll(slab_ty, 1, 1) + np.roll(slab_ty, -1, 1)) * 0.2

    nx = -dx_h + slab_tx
    ny = -dy_h + slab_ty
    nz = np.ones_like(ice_height)
    inv_len = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz)
    nx *= inv_len
    ny *= inv_len
    r = np.clip(np.round((nx * 0.5 + 0.5) * 255.0), 0, 255).astype(np.uint8)
    g = np.clip(np.round((ny * 0.5 + 0.5) * 255.0), 0, 255).astype(np.uint8)

    # Swirling domain-warped internal frost clouds + primary/secondary crack frost haloing
    cw_x = periodic_fbm(size, [(3, 0.55), (7, 0.35)], rng) * (0.06 * size)
    cw_y = periodic_fbm(size, [(3, 0.55), (7, 0.35)], rng) * (0.06 * size)
    base_clouds = periodic_fbm(size, [(2, 0.48), (5, 0.36), (11, 0.24), (24, 0.14)], rng, aniso_y=1.0)
    gx_i, gy_i = np.meshgrid(np.arange(size, dtype=np.float64), np.arange(size, dtype=np.float64), indexing="xy")
    sx = np.mod(gx_i + cw_x, size)
    sy = np.mod(gy_i + cw_y, size)
    ix0 = np.floor(sx).astype(np.int32) % size
    iy0 = np.floor(sy).astype(np.int32) % size
    ix1 = (ix0 + 1) % size
    iy1 = (iy0 + 1) % size
    fx = sx - np.floor(sx)
    fy = sy - np.floor(sy)
    warped_clouds = (
        base_clouds[iy0, ix0] * (1.0 - fx) * (1.0 - fy)
        + base_clouds[iy0, ix1] * fx * (1.0 - fy)
        + base_clouds[iy1, ix0] * (1.0 - fx) * fy
        + base_clouds[iy1, ix1] * fx * fy
    )
    warped_clouds = (warped_clouds - np.mean(warped_clouds)) / (np.std(warped_clouds) + 1e-8)
    cloud_field = 0.5 + 0.34 * np.tanh(warped_clouds * 1.15)

    frost_halo = np.exp(-((edge_lg / 0.022) ** 1.5)) + 0.45 * np.exp(-((edge_med / 0.024) ** 1.6))
    bubble_noise = rng.uniform(0.0, 1.0, size=(size, size))
    bubble_pockets = np.clip(cloud_field * 0.75 + frost_halo * 0.55, 0.0, 1.0)
    bubbles = (bubble_noise > (0.988 - 0.032 * bubble_pockets)).astype(np.float64) * (0.35 + 0.65 * bubble_pockets)

    internal_a = np.clip(cloud_field * 0.82 + 0.28 * frost_halo + bubbles * 0.40, 0.0, 1.0)
    internal_a += (115.0 / 255.0) - np.mean(internal_a)
    a = np.clip(np.round(internal_a * 255.0), 8, 248).astype(np.uint8)

    return Image.fromarray(np.stack([r, g, b, a], axis=-1), mode="RGBA")


def main() -> None:
    tex_dir = Path(__file__).resolve().parent.parent / "data" / "textures"
    tex_dir.mkdir(parents=True, exist_ok=True)

    ice_path = tex_dir / "terrain_ice.png"
    ice = build_ice(1024)
    ice.save(ice_path, optimize=True)
    print(f"Wrote {ice_path} (1024x1024 RGBA)")


if __name__ == "__main__":
    main()
