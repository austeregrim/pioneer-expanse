#!/usr/bin/env python3
"""Generate seamless 512x512 tangent-space weathered stone normal & diffuse maps.

Produces angular fractured mineral stone textures for SurfaceScatter (with zero craters):
  - data/textures/surface_rock_normal.png  (crisp cleavage micro-facets + stone grain)
  - data/textures/surface_rock_diffuse.png (neutral mineral albedo + fracture seam AO)
"""

from pathlib import Path
import numpy as np
from PIL import Image


def periodic_fbm(size: int, base_octaves: list[tuple[int, float]], rng: np.random.Generator) -> np.ndarray:
    """Synthesize seamless periodic heightfield using band-limited FFT noise."""
    fy = np.fft.fftfreq(size, d=1.0 / size)
    fx = np.fft.fftfreq(size, d=1.0 / size)
    KX, KY = np.meshgrid(fx, fy, indexing="xy")
    K = np.sqrt(KX ** 2 + KY ** 2)

    height = np.zeros((size, size), dtype=np.float64)
    for freq, amp in base_octaves:
        phase = rng.uniform(0.0, 2.0 * np.pi, size=(size, size))
        re = rng.normal(0.0, 1.0, size=(size, size))
        im = rng.normal(0.0, 1.0, size=(size, size))
        spec = (re + 1j * im) * np.exp(1j * phase)
        band = np.exp(-0.5 * ((K - freq) / max(1.0, freq * 0.50)) ** 2)
        band[0, 0] = 0.0
        layer = np.fft.ifft2(spec * band).real
        std = np.std(layer)
        if std > 1e-8:
            layer /= std
        height += amp * layer
    return height


def periodic_voronoi_cleavage(
    size: int, num_cells: int, sharpness: float, rng: np.random.Generator
) -> tuple[np.ndarray, np.ndarray]:
    """Compute seamless toroidal F2 - F1 distance field for angular stone cleavage facets."""
    pts = rng.uniform(0.0, 1.0, size=(num_cells, 2))
    coords = np.linspace(0.0, 1.0, size, endpoint=False)
    gx, gy = np.meshgrid(coords, coords, indexing="xy")

    d1 = np.full((size, size), 10.0, dtype=np.float64)
    d2 = np.full((size, size), 10.0, dtype=np.float64)
    cell_id = np.zeros((size, size), dtype=np.int32)

    for idx, (px, py) in enumerate(pts):
        dx = np.abs(gx - px)
        dx = np.minimum(dx, 1.0 - dx)
        dy = np.abs(gy - py)
        dy = np.minimum(dy, 1.0 - dy)
        dist = np.sqrt(dx * dx + dy * dy)
        mask1 = dist < d1
        d2 = np.where(mask1, d1, np.minimum(d2, dist))
        d1 = np.where(mask1, dist, d1)
        cell_id = np.where(mask1, idx, cell_id)

    ridge = np.clip((d2 - d1) * np.sqrt(num_cells) * sharpness, 0.0, 1.0)
    bevel = ridge * ridge * (3.0 - 2.0 * ridge)
    # Per-facet subtle tilt/elevation step
    facet_vals = rng.uniform(-1.0, 1.0, size=num_cells)
    facet_step = facet_vals[cell_id]
    return bevel, facet_step


def main() -> None:
    size = 512
    rng = np.random.default_rng(20261213)

    macro = periodic_fbm(
        size,
        [(2, 0.42), (4, 0.30), (8, 0.18), (16, 0.09), (32, 0.04)],
        rng,
    )
    grain = periodic_fbm(
        size,
        [(18, 0.35), (36, 0.30), (64, 0.22), (96, 0.13)],
        rng,
    )
    mottle = periodic_fbm(size, [(5, 0.45), (12, 0.32), (24, 0.18)], rng)

    cleavage_a, step_a = periodic_voronoi_cleavage(size, 32, 2.25, rng)
    cleavage_b, _ = periodic_voronoi_cleavage(size, 96, 2.80, rng)
    # Sharper hairline fracture mask for diffuse AO (prevents wide blurry bands)
    seam_line_a = np.clip(cleavage_a * 4.5, 0.0, 1.0)
    seam_line_b = np.clip(cleavage_b * 5.0, 0.0, 1.0)

    # Combine macro stone undulations, angular cleavage planes/steps, and fine mineral grain
    height = (
        0.38 * macro
        + 0.36 * (cleavage_a * 2.0 - 1.0)
        + 0.14 * step_a
        + 0.16 * (cleavage_b * 2.0 - 1.0)
        + 0.14 * grain
    )
    height = (height - np.mean(height)) / (np.std(height) + 1e-8)

    # Crisp weathered stone cleavage relief (zero circular craters)
    strength = 0.70
    dx = (np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)) * 0.5 * strength
    dy = (np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)) * 0.5 * strength

    nx = -dx
    ny = -dy
    nz = np.ones_like(height)
    inv_len = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz)
    nx *= inv_len
    ny *= inv_len
    nz *= inv_len

    normal_rgb = np.stack(
        [
            np.clip(np.round((nx * 0.5 + 0.5) * 255.0), 0, 255),
            np.clip(np.round((ny * 0.5 + 0.5) * 255.0), 0, 255),
            np.clip(np.round((nz * 0.5 + 0.5) * 255.0), 0, 255),
        ],
        axis=-1,
    ).astype(np.uint8)

    # Neutral light-mid mineral albedo (~185..240) with crevice AO along fracture seams
    mottle_n = np.clip(mottle * 0.16 + 0.5, 0.0, 1.0)
    macro_n = np.clip(macro * 0.15 + 0.5, 0.0, 1.0)
    grain_n = np.clip(grain * 0.14 + 0.5, 0.0, 1.0)
    seam_ao = (0.84 + 0.16 * seam_line_a) * (0.91 + 0.09 * seam_line_b)
    base_val = (190.0 + 24.0 * macro_n + 18.0 * mottle_n + 14.0 * grain_n) * seam_ao
    diff_r = np.clip(np.round(base_val * 1.01), 175, 242)
    diff_g = np.clip(np.round(base_val * 0.995), 172, 240)
    diff_b = np.clip(np.round(base_val * 0.975), 168, 236)
    diffuse_rgb = np.stack([diff_r, diff_g, diff_b], axis=-1).astype(np.uint8)

    tex_dir = Path(__file__).resolve().parent.parent / "data" / "textures"
    tex_dir.mkdir(parents=True, exist_ok=True)
    normal_path = tex_dir / "surface_rock_normal.png"
    diffuse_path = tex_dir / "surface_rock_diffuse.png"

    Image.fromarray(normal_rgb, mode="RGB").save(normal_path, optimize=True)
    Image.fromarray(diffuse_rgb, mode="RGB").save(diffuse_path, optimize=True)
    print(f"Wrote {normal_path} and {diffuse_path} ({size}x{size})")


if __name__ == "__main__":
    main()
