#!/usr/bin/env python3
"""
Generate data/galaxy_4k.png (4096x4096 RGBA) combining Pioneer's exact
DensityMapGalaxy math (data/galaxy_dense.bmp) and authentic palette
(data/galaxy_colour.png) with Hubble M101-style photographic detail:
  - Warm cream-peach galactic bar & nucleus (non-blown-out, <1% clipped)
  - Razor-sharp, branching rusty-mahogany dust tendrils via selective reddening
  - Feathery ice-blue / silver-white OB star-forming complexes
  - True 8x supersampled (32,768 x 32,768 -> 4,096 x 4,096 via 8x8 area average)
    tiled starfield & micro-cluster rendering (~318,500 PSF-resolved stars)

Usage:
    python3 scripts/generate_galaxy_map.py
"""

import os
import time
import numpy as np
from PIL import Image

SEED = 0x50104E34
SIZE = 4096
SS = 8  # 8x supersampling -> 32,768 x 32,768 effective resolution
TILE_4K = 512  # 8x8 = 64 tiles of 512x512 4K pixels (4096x4096 sub-pixels each)
GALAXY_RADIUS_LY = 50000.0
LY_PER_PX = (2.0 * GALAXY_RADIUS_LY) / SIZE  # ~24.414 ly/px

ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DENSE_PATH = os.path.join(ROOT_DIR, "data", "galaxy_dense.bmp")
COLOUR_PATH = os.path.join(ROOT_DIR, "data", "galaxy_colour.png")
OUTPUT_PATH = os.path.join(ROOT_DIR, "data", "galaxy_4k.png")


def gaussian_blur_fft(arr: np.ndarray, sigma: float, freq_r2: np.ndarray | None = None,
                      fft_cache: np.ndarray | None = None) -> np.ndarray:
    """Exact float32 Gaussian blur via rfft2."""
    h, w = arr.shape
    if freq_r2 is None:
        fy = np.fft.fftfreq(h)[:, None]
        fx = np.fft.rfftfreq(w)[None, :]
        freq_r2 = (fx * fx + fy * fy).astype(np.float32)
    kernel = np.exp(-2.0 * (np.pi ** 2) * (sigma ** 2) * freq_r2).astype(np.float32)
    spec = fft_cache if fft_cache is not None else np.fft.rfft2(arr)
    return np.fft.irfft2(spec * kernel, s=(h, w)).astype(np.float32)


def make_fbm(rng: np.random.Generator, size: int, octaves: list[tuple[int, float]]) -> np.ndarray:
    """Generate normalized multi-octave smooth noise in [0, 1]."""
    acc = np.zeros((size, size), dtype=np.float32)
    weight_sum = 0.0
    for grid_res, weight in octaves:
        grid = rng.uniform(0.0, 1.0, size=(grid_res, grid_res)).astype(np.float32)
        im = Image.fromarray(grid, mode="F").resize((size, size), resample=Image.Resampling.BICUBIC)
        acc += np.asarray(im, dtype=np.float32) * weight
        weight_sum += weight
    acc /= max(weight_sum, 1e-6)
    return np.clip(acc, 0.0, 1.0)


def sample_bilinear_periodic(grid: np.ndarray, wx: np.ndarray, wy: np.ndarray, scale: float) -> np.ndarray:
    """Sample a 2D periodic noise grid smoothly at warped floating-point coordinates."""
    gh, gw = grid.shape
    u = wx * scale
    v = wy * scale
    u0 = np.floor(u).astype(np.int32)
    v0 = np.floor(v).astype(np.int32)
    fu = (u - u0).astype(np.float32)
    fv = (v - v0).astype(np.float32)
    # Smoothstep interpolation avoids grid axis artifacts
    fu = fu * fu * (3.0 - 2.0 * fu)
    fv = fv * fv * (3.0 - 2.0 * fv)

    x0 = np.mod(u0, gw)
    y0 = np.mod(v0, gh)
    x1 = (x0 + 1) % gw
    y1 = (y0 + 1) % gh

    c00 = grid[y0, x0]
    c01 = grid[y0, x1]
    c10 = grid[y1, x0]
    c11 = grid[y1, x1]
    return (c00 * (1.0 - fu) + c01 * fu) * (1.0 - fv) + (c10 * (1.0 - fu) + c11 * fu) * fv


def make_ridged_dust_tendrils(rng: np.random.Generator, size: int,
                              dx: np.ndarray, dy: np.ndarray, r_px: np.ndarray) -> np.ndarray:
    """
    Domain-warped 3-octave ridged multifractal filaments sheared gently along
    spiral tangents to produce crisp, branching Hubble-style dust tendrils.
    """
    # Compute smooth low-frequency domain warp + spiral shear
    warp_x = (make_fbm(rng, size, [(24, 0.65), (64, 0.35)]) - 0.5) * 46.0
    warp_y = (make_fbm(rng, size, [(24, 0.65), (64, 0.35)]) - 0.5) * 46.0

    # Gentle spiral tangential twist so filaments curve along arms
    r_safe = np.maximum(r_px, 40.0)
    ux = -dy / r_safe
    uy = dx / r_safe
    twist = np.sin(np.log1p(r_px / 85.0) * 3.0) * 28.0
    wx = (dx + size * 0.5) + warp_x + ux * twist
    wy = (dy + size * 0.5) + warp_y + uy * twist

    octaves = [
        (160, 0.50, 160.0 / size),
        (360, 0.32, 360.0 / size),
        (760, 0.18, 760.0 / size),
    ]
    acc = np.zeros((size, size), dtype=np.float32)
    for g_res, weight, freq in octaves:
        grid = rng.uniform(0.0, 1.0, size=(g_res, g_res)).astype(np.float32)
        n = sample_bilinear_periodic(grid, wx, wy, freq)
        # Soft wispy filaments (power 2.1 + smooth noise gate avoids closed "cracked-mud" cell loops)
        ridge = np.power(np.clip(1.0 - np.abs(2.0 * n - 1.0), 0.0, 1.0), 2.1)
        acc += ridge * weight
    # Break continuous ridge loops into organic wispy spiral fragments
    breakup = make_fbm(rng, size, [(48, 0.55), (128, 0.45)])
    return np.clip(acc * np.clip((breakup - 0.25) * 1.9, 0.0, 1.25), 0.0, 1.0)


def fit_bar_angle(d_broad: np.ndarray, dx: np.ndarray, dy: np.ndarray, r_px: np.ndarray) -> float:
    """Fit central galactic bar orientation from inner high-density region."""
    mask = (r_px >= 90.0) & (r_px <= 390.0)
    w = np.power(np.maximum(d_broad[mask], 0.0), 3.0)
    cxx = np.sum(w * (dx[mask] ** 2))
    cyy = np.sum(w * (dy[mask] ** 2))
    cxy = np.sum(w * dx[mask] * dy[mask])
    return float(0.5 * np.arctan2(2.0 * cxy, cxx - cyy))


def build_star_psfs() -> dict[int, list[tuple[int, int, float]]]:
    """
    Precompute circular optical PSF kernels at 8x sub-pixel resolution.
    Total PSF weights are scaled relative to an 8x8 (64 sub-pixel) block so
    exact 8x8 area downscaling yields natural, anti-aliased 4K star fluxes.
    """
    specs = [
        # (tier, radius_ss, sigma_ss, is_moffat, target_flux_sum)
        (0, 3, 1.6, False, 48.0),   # Fine 1px field & bulge stars (~0.75 4K-px flux)
        (1, 5, 2.5, False, 68.0),   # Medium OB micro-cluster stars (~1.06 4K-px flux)
        (2, 8, 3.8, False, 118.0),  # Bright OB / medium beacons (~1.84 4K-px flux)
        (3, 13, 5.5, True, 195.0),  # Bright giant / supergiant beacons (~3.05 4K-px flux)
    ]
    psfs: dict[int, list[tuple[int, int, float]]] = {}
    for tier, rad, sigma, is_moffat, target_sum in specs:
        taps: list[tuple[int, int, float]] = []
        raw_sum = 0.0
        for oy in range(-rad, rad + 1):
            for ox in range(-rad, rad + 1):
                d2 = float(ox * ox + oy * oy)
                if d2 > float(rad * rad):
                    continue
                if is_moffat:
                    w = (1.0 + d2 / (sigma * sigma)) ** (-2.2)
                else:
                    w = float(np.exp(-d2 / (2.0 * sigma * sigma)))
                if w < 0.008:
                    continue
                taps.append((oy, ox, w))
                raw_sum += w
        scale = target_sum / max(raw_sum, 1e-6)
        psfs[tier] = [(oy, ox, float(w * scale)) for oy, ox, w in taps]
    return psfs


def _catmull_rom_weights(t: float) -> tuple[float, float, float, float]:
    t2 = t * t
    t3 = t2 * t
    return (
        -0.5 * t + t2 - 0.5 * t3,
        1.0 - 2.5 * t2 + 1.5 * t3,
        0.5 * t + 2.0 * t2 - 1.5 * t3,
        -0.5 * t2 + 0.5 * t3,
    )


def _upsample_8x_tile(padded_tile: np.ndarray) -> np.ndarray:
    """
    Seamless separable Catmull-Rom bicubic 8x upsampler on float32 (H+4, W+4, C)
    returning (H*8, W*8, C) clamped to [0, 1].
    """
    h = padded_tile.shape[0] - 4
    w = padded_tile.shape[1] - 4
    c = padded_tile.shape[2]

    def interp_axis0(arr: np.ndarray, length: int) -> np.ndarray:
        out = np.empty((length, SS, arr.shape[1], c), dtype=np.float32)
        for s in range(SS):
            if s < 4:
                base = 1
                t = (s + 4.5) / float(SS)
            else:
                base = 2
                t = (s - 3.5) / float(SS)
            w0, w1, w2, w3 = _catmull_rom_weights(t)
            out[:, s] = (
                w0 * arr[base - 1 : base - 1 + length]
                + w1 * arr[base : base + length]
                + w2 * arr[base + 1 : base + 1 + length]
                + w3 * arr[base + 2 : base + 2 + length]
            )
        return out.reshape(length * SS, arr.shape[1], c)

    tmp = interp_axis0(padded_tile, h)
    out_t = interp_axis0(np.transpose(tmp, (1, 0, 2)), w)
    return np.clip(np.transpose(out_t, (1, 0, 2)), 0.0, 1.0)


def render_supersampled_8x(
    rgb_base: np.ndarray,
    alpha_base: np.ndarray,
    star_x_ss: np.ndarray,
    star_y_ss: np.ndarray,
    star_rgba: np.ndarray,
    star_tier: np.ndarray,
) -> tuple[np.ndarray, np.ndarray]:
    """
    Render the galaxy at 32,768 x 32,768 (8x supersampled) in 512px-4K tiles
    (4096 x 4096 sub-pixels per tile) and downscale via exact 8x8 area averaging.
    """
    psfs = build_star_psfs()
    tile_ss = TILE_4K * SS  # 4096 sub-pixels
    margin_ss = 16  # > max PSF radius (13) so stars straddling tile edges never clip
    n_tiles = SIZE // TILE_4K

    # Pad full 4K RGBA base by 2 pixels on all sides for exact C^1-continuous Catmull-Rom tiles
    base_rgba = np.empty((SIZE, SIZE, 4), dtype=np.float32)
    base_rgba[:, :, :3] = rgb_base
    base_rgba[:, :, 3] = alpha_base
    padded_base = np.pad(base_rgba, ((2, 2), (2, 2), (0, 0)), mode="edge")
    del base_rgba

    out_rgb = np.empty((SIZE, SIZE, 3), dtype=np.float32)
    out_alpha = np.empty((SIZE, SIZE), dtype=np.float32)

    # Pre-split star arrays by tier for fast vectorized splatting
    tier_indices = {t: np.where(star_tier == t)[0] for t in psfs}

    for ty in range(n_tiles):
        y0 = ty * TILE_4K
        y1 = y0 + TILE_4K
        sy0 = y0 * SS
        sy1 = y1 * SS

        for tx in range(n_tiles):
            x0 = tx * TILE_4K
            x1 = x0 + TILE_4K
            sx0 = x0 * SS
            sx1 = x1 * SS

            # 1. Seamless bicubic upsample of base galaxy slice to 8x (4096x4096x4)
            tile_rgba = _upsample_8x_tile(padded_base[y0 : y1 + 4, x0 : x1 + 4])
            tile_rgb = tile_rgba[:, :, :3]
            tile_alpha = tile_rgba[:, :, 3]

            # 2. Splat all PSF-resolved 8x stars overlapping this tile
            tile_star = np.zeros((tile_ss, tile_ss, 4), dtype=np.float32)

            for tier, taps in psfs.items():
                t_idx = tier_indices[tier]
                if t_idx.size == 0:
                    continue
                xs_t = star_x_ss[t_idx]
                ys_t = star_y_ss[t_idx]
                in_tile = (
                    (xs_t >= sx0 - margin_ss) & (xs_t < sx1 + margin_ss)
                    & (ys_t >= sy0 - margin_ss) & (ys_t < sy1 + margin_ss)
                )
                if not np.any(in_tile):
                    continue

                sel = t_idx[in_tile]
                lx = np.round(star_x_ss[sel]).astype(np.int32) - sx0
                ly = np.round(star_y_ss[sel]).astype(np.int32) - sy0
                s_vals = star_rgba[sel]

                for oy, ox, w in taps:
                    yy = ly + oy
                    xx = lx + ox
                    m = (yy >= 0) & (yy < tile_ss) & (xx >= 0) & (xx < tile_ss)
                    if np.any(m):
                        np.add.at(tile_star, (yy[m], xx[m]), s_vals[m] * w)

            # 3. Screen-blend stars at 8x sub-pixel resolution
            tile_rgb = np.clip(tile_rgb + tile_star[:, :, :3] * (1.0 - 0.72 * tile_rgb), 0.0, 1.0)
            tile_alpha = np.clip(tile_alpha + tile_star[:, :, 3] * (1.0 - 0.55 * tile_alpha), 0.0, 1.0)

            # 4. Exact 8x8 area-average downscale to 512x512 4K tile
            out_rgb[y0:y1, x0:x1] = tile_rgb.reshape(TILE_4K, SS, TILE_4K, SS, 3).mean(axis=(1, 3))
            out_alpha[y0:y1, x0:x1] = tile_alpha.reshape(TILE_4K, SS, TILE_4K, SS).mean(axis=(1, 3))

    return out_rgb, out_alpha


def generate_galaxy_4k() -> None:
    t_start = time.time()
    rng = np.random.default_rng(SEED)

    if not os.path.exists(DENSE_PATH):
        raise FileNotFoundError(f"Missing density map: {DENSE_PATH}")
    if not os.path.exists(COLOUR_PATH):
        raise FileNotFoundError(f"Missing reference colour map: {COLOUR_PATH}")

    print(f"Loading {DENSE_PATH} and {COLOUR_PATH} ...")
    dense_im = Image.open(DENSE_PATH).convert("L")
    dense_up = dense_im.resize((SIZE, SIZE), resample=Image.Resampling.LANCZOS)
    D = np.clip(np.asarray(dense_up, dtype=np.float32) / 255.0, 0.0, 1.0)

    colour_im = Image.open(COLOUR_PATH).convert("RGB")
    colour_up = colour_im.resize((SIZE, SIZE), resample=Image.Resampling.LANCZOS)
    C_ref = np.clip(np.asarray(colour_up, dtype=np.float32) / 255.0, 0.0, 1.0)

    # Pioneer's exact column-integrated density from DensityMapGalaxy::GetSectorDensity
    dropoff_scale = np.maximum(1.0, 3.5 - 2.5 * D)
    D_col = D / dropoff_scale
    D_col_norm = np.clip(D_col / max(float(D_col.max()), 1e-6), 0.0, 1.0)

    half = SIZE * 0.5
    yy, xx = np.mgrid[0:SIZE, 0:SIZE]
    dx = (xx - half).astype(np.float32)
    dy = (yy - half).astype(np.float32)
    r_px = np.hypot(dx, dy)
    r_ly = r_px * LY_PER_PX

    print("Running multi-scale FFT decomposition ...")
    fy = np.fft.fftfreq(SIZE)[:, None]
    fx = np.fft.rfftfreq(SIZE)[None, :]
    freq_r2 = (fx * fx + fy * fy).astype(np.float32)

    fft_D = np.fft.rfft2(D)
    D_broad = np.clip(gaussian_blur_fft(D, 120.0, freq_r2, fft_D), 0.0, 1.0)
    D_arm = np.clip(gaussian_blur_fft(D, 28.0, freq_r2, fft_D), 0.0, 1.0)
    D_knot = np.clip(gaussian_blur_fft(D, 7.0, freq_r2, fft_D), 0.0, 1.0)
    D_smooth = np.clip(gaussian_blur_fft(D, 2.5, freq_r2, fft_D), 0.0, 1.0)
    del fft_D

    L_ref = 0.299 * C_ref[:, :, 0] + 0.587 * C_ref[:, :, 1] + 0.114 * C_ref[:, :, 2]
    L_ref_arm = np.clip(gaussian_blur_fft(L_ref, 24.0, freq_r2), 0.0, 1.0)

    bar_ang = fit_bar_angle(D_broad, dx, dy, r_px)
    print(f"Detected bar angle: {np.degrees(bar_ang):.2f} deg")
    cos_b, sin_b = np.cos(bar_ang), np.sin(bar_ang)
    xb = dx * cos_b + dy * sin_b
    yb = -dx * sin_b + dy * cos_b
    r_bar_ell = np.hypot(xb, yb / 0.50)

    core_geom = 0.70 * np.exp(-((r_bar_ell / 420.0) ** 2)) + 0.30 * np.exp(-((r_px / 280.0) ** 2))
    core_weight = np.clip(core_geom * np.clip(D_broad / 0.35, 0.0, 1.25), 0.0, 1.0)

    print("Synthesizing feathery clouds & ridged dust tendrils ...")
    fbm_feathery = make_fbm(rng, SIZE, [(128, 0.24), (256, 0.24), (512, 0.22), (1024, 0.18), (2048, 0.12)])
    fbm_lacy = make_fbm(rng, SIZE, [(192, 0.22), (384, 0.28), (768, 0.28), (1536, 0.22)])
    fbm_grain = rng.normal(0.0, 1.0, size=(SIZE, SIZE)).astype(np.float32)
    fbm_grain = np.clip(gaussian_blur_fft(fbm_grain, 0.75, freq_r2) * 0.15, -0.25, 0.25)

    ridged_tendrils = make_ridged_dust_tendrils(rng, SIZE, dx, dy, r_px)

    # 1. Domain-warped ridged multifractal dust optical depth (tau)
    # Anchor to real troughs in D and real sharp dark veins in C_ref (like inner bar spiral!)
    R_dust_dense = np.clip(D_arm - D_smooth, 0.0, 1.0)
    R_dust_ref = np.clip(L_ref_arm - L_ref, 0.0, 1.0)

    disc_env = np.clip((D_broad - 0.015) / 0.12, 0.0, 1.0)
    # Keep tiny innermost Sag A* nucleus (r < 350 ly) bright while letting dust spiral right up to it
    dust_inner_mask = np.clip((r_ly - 320.0) / 480.0, 0.12, 1.0) * np.clip((43000.0 - r_ly) / 5000.0, 0.0, 1.0)

    # Combine real troughs + fine C_ref dust veins + wispy spiral dust tendrils (faded inside smooth bulge)
    bulge_dust_fade = (1.0 - 0.90 * core_weight) * np.clip((r_ly - 2400.0) / 3800.0, 0.0, 1.0)
    tendril_arms = ridged_tendrils * np.clip(D_arm * 1.15, 0.0, 1.0) * bulge_dust_fade
    tau = (
        R_dust_dense * 2.9
        + R_dust_ref * 4.8
        + tendril_arms * (0.55 + 1.55 * R_dust_dense + 0.75 * R_dust_ref)
    ) * disc_env * dust_inner_mask
    tau = np.clip(tau, 0.0, 1.65)

    # 2. Extract authentic chrominance from C_ref + Pioneer density math
    # Normalize C_ref chrominance so we adopt its exact Milky Way palette:
    # warm cream-peach bar, silver-blue to ice-blue arms, subtle natural 0.4% dusty-rose H-II
    c_lum = np.maximum(L_ref, 1e-4)
    c_chroma = C_ref / c_lum[:, :, None]
    # Limit extreme chroma amplification in near-black outer pixels
    chroma_blend = np.clip((L_ref - 0.02) / 0.12, 0.0, 1.0)
    # Neutral cool-silver fallback outside C_ref's bright regions
    fallback_chroma = np.empty_like(C_ref)
    fallback_chroma[:, :, 0] = 0.86 * (1.0 - core_weight) + 1.08 * core_weight
    fallback_chroma[:, :, 1] = 0.98 * (1.0 - core_weight) + 1.00 * core_weight
    fallback_chroma[:, :, 2] = 1.14 * (1.0 - core_weight) + 0.90 * core_weight
    target_chroma = fallback_chroma * (1.0 - chroma_blend[:, :, None]) + c_chroma * chroma_blend[:, :, None]
    target_chroma = np.clip(target_chroma, 0.55, 1.45)

    # Subtle natural dusty-rose H-II pockets strictly where C_ref already has red > green excess
    hii_ref_mask = np.clip((C_ref[:, :, 0] - C_ref[:, :, 1] - 0.055) / 0.14, 0.0, 1.0)
    hii_ref_mask *= np.clip((r_ly - 7000.0) / 2500.0, 0.0, 1.0) * np.clip(fbm_lacy * 1.4, 0.25, 1.0)

    # 3. Feathery, ragged ice-blue OB star-forming complexes at real spiral-arm density peaks
    K_ob = np.clip((D_knot - D_arm * 1.02 - 0.012) / 0.055, 0.0, 1.0)
    ob_mask = np.clip((r_ly - 6800.0) / 2400.0, 0.0, 1.0) * np.clip((D_arm - 0.12) / 0.22, 0.0, 1.0)
    ob_raw = K_ob * ob_mask
    ob_glow = gaussian_blur_fft(ob_raw, 8.0, freq_r2)
    ob_core = gaussian_blur_fft(np.power(ob_raw, 1.35), 2.5, freq_r2)
    # Lacy/ragged wispy breakup -> authentic star-forming clouds, NEVER smooth round blobs
    lacy_mask = np.clip((fbm_lacy - 0.28) / 0.52, 0.08, 1.25)
    ob_complex = np.clip((ob_glow * 1.45 + ob_core * 1.85) * lacy_mask, 0.0, 1.0)

    print("Compositing Hubble-style HDR radiance & selective dust reddening ...")
    # Base unresolved starlight luminance driven by Pioneer density + C_ref structure + feathery texture
    feathery_mod = np.clip(0.68 + 0.64 * fbm_feathery + 0.18 * (fbm_lacy - 0.5), 0.35, 1.45)
    # Keep arms luminous silver-blue while compressing core bulge smoothly
    arm_density = np.clip(D_smooth * 0.72 + D_arm * 0.38, 0.0, 1.15)
    base_lum = (
        np.power(D_col_norm, 0.74) * 0.42
        + arm_density * 0.48
        + L_ref * 0.36
    ) * feathery_mod
    base_lum *= (1.0 + fbm_grain * (0.28 + 0.72 * core_weight))

    # Boost gentle central nucleus glow while preserving warm cream-peach & avoiding blowout
    nucleus_glow = 0.78 * np.exp(-((r_ly / 1850.0) ** 2)) + 0.58 * core_weight
    hdr = np.empty((SIZE, SIZE, 3), dtype=np.float32)
    hdr[:, :, 0] = (base_lum + nucleus_glow * 0.84) * target_chroma[:, :, 0]
    hdr[:, :, 1] = (base_lum + nucleus_glow * 0.82) * target_chroma[:, :, 1]
    hdr[:, :, 2] = (base_lum + nucleus_glow * 0.80) * target_chroma[:, :, 2]

    # Add feathery ice-blue / silver-white OB star-forming clouds
    hdr[:, :, 0] += ob_complex * 0.50
    hdr[:, :, 1] += ob_complex * 0.65
    hdr[:, :, 2] += ob_complex * 0.88

    # Add delicate natural dusty coral-rose H-II accents from C_ref
    hdr[:, :, 0] += hii_ref_mask * 0.30
    hdr[:, :, 1] += hii_ref_mask * 0.16
    hdr[:, :, 2] += hii_ref_mask * 0.15

    # Physical wavelength-dependent interstellar reddening through dust tendrils:
    # B attenuates strongest, R weakest -> edges turn warm rusty-mahogany/terracotta!
    tr_r = np.exp(-0.70 * tau)
    tr_g = np.exp(-1.05 * tau)
    tr_b = np.exp(-1.42 * tau)
    hdr[:, :, 0] *= tr_r
    hdr[:, :, 1] *= tr_g
    hdr[:, :, 2] *= tr_b

    # Subtle forward-scattered rusty-terracotta edge highlight inside moderate-opacity dust lanes
    dust_edge_glow = (1.0 - tr_g) * np.exp(-0.85 * tau) * np.clip(D_arm * 0.75 + core_weight * 0.65, 0.05, 0.85)
    hdr[:, :, 0] += dust_edge_glow * 0.16
    hdr[:, :, 1] += dust_edge_glow * 0.085
    hdr[:, :, 2] += dust_edge_glow * 0.048

    # Hue-preserving filmic luminance compression:
    # Keeps center 400x400 warm cream-peach ~[224, 208, 190], <1% clipped 255
    lum_hdr = np.maximum(0.299 * hdr[:, :, 0] + 0.587 * hdr[:, :, 1] + 0.114 * hdr[:, :, 2], 1e-6)
    lum_mapped = (lum_hdr * 1.24) / (1.0 + 0.88 * lum_hdr)
    # Soft shoulder near 0.925 so nucleus gently peaks without harsh clipping
    lum_mapped = np.power(np.clip(lum_mapped, 0.0, 0.925), 0.92)
    rgb = np.clip(hdr * (lum_mapped / lum_hdr)[:, :, None], 0.0, 0.935)

    # Clean alpha channel driven by luminance & density, fading cleanly to 0 outside disc
    outer_fade = np.clip((GALAXY_RADIUS_LY * 0.985 - r_ly) / 4200.0, 0.0, 1.0)
    lum_out = 0.299 * rgb[:, :, 0] + 0.587 * rgb[:, :, 1] + 0.114 * rgb[:, :, 2]
    dens_alpha = np.clip(D_broad * 1.40 + D_arm * 0.90 + tau * 0.30 * disc_env, 0.0, 1.0)
    alpha = np.clip((lum_out * 1.38 + dens_alpha * 0.35 + ob_complex * 0.35) * outer_fade, 0.0, 1.0)
    alpha = np.clip((alpha - 0.015) / 0.985, 0.0, 1.0)

    print("Sampling ~318,500 stars for 8x (32,768 x 32,768) supersampled rendering ...")
    prob_arm = np.power(np.clip(D, 0.0, 1.0), 1.75) * (1.0 - 0.70 * core_weight) * outer_fade
    prob_arm_flat = (prob_arm / max(float(np.sum(prob_arm)), 1e-6)).ravel()

    prob_ob = np.power(np.clip(ob_complex + ob_core * 1.4, 0.0, 1.0), 1.45) * outer_fade
    prob_ob_flat = (prob_ob / max(float(np.sum(prob_ob)), 1e-6)).ravel()

    prob_bulge = np.power(np.clip(core_weight * (0.4 + 0.6 * D), 0.0, 1.0), 1.35)
    prob_bulge_flat = (prob_bulge / max(float(np.sum(prob_bulge)), 1e-6)).ravel()

    def sample_coords_ss(prob_flat: np.ndarray, count: int) -> tuple[np.ndarray, np.ndarray]:
        idx = rng.choice(SIZE * SIZE, size=count, replace=True, p=prob_flat)
        py = ((idx // SIZE).astype(np.float32) + rng.uniform(0.0, 1.0, size=count).astype(np.float32)) * SS
        px = ((idx % SIZE).astype(np.float32) + rng.uniform(0.0, 1.0, size=count).astype(np.float32)) * SS
        return px, py

    all_x: list[np.ndarray] = []
    all_y: list[np.ndarray] = []
    all_rgba: list[np.ndarray] = []
    all_tier: list[np.ndarray] = []

    def append_stars(xs: np.ndarray, ys: np.ndarray, cols: np.ndarray,
                     ints: np.ndarray, alpha_scale: float, tiers: np.ndarray) -> None:
        rgba_s = np.empty((xs.size, 4), dtype=np.float32)
        rgba_s[:, :3] = cols * ints[:, None]
        rgba_s[:, 3] = ints * alpha_scale
        all_x.append(xs)
        all_y.append(ys)
        all_rgba.append(rgba_s)
        all_tier.append(tiers)

    # 1) ~210,000 sharp disc & arm field stars (tier 0)
    n_field = 210000
    fx_s, fy_s = sample_coords_ss(prob_arm_flat, n_field)
    f_temp = rng.uniform(0.0, 1.0, size=n_field)
    f_col = np.empty((n_field, 3), dtype=np.float32)
    m_ib = f_temp < 0.40
    m_sw = (f_temp >= 0.40) & (f_temp < 0.74)
    m_wc = (f_temp >= 0.74) & (f_temp < 0.92)
    m_am = f_temp >= 0.92
    f_col[m_ib] = [0.74, 0.87, 1.00]  # Ice-blue
    f_col[m_sw] = [0.94, 0.96, 1.00]  # Silver-white
    f_col[m_wc] = [1.00, 0.91, 0.78]  # Warm cream
    f_col[m_am] = [1.00, 0.75, 0.54]  # Faint amber
    f_int = rng.uniform(0.18, 0.62, size=n_field).astype(np.float32)
    append_stars(fx_s, fy_s, f_col, f_int, 0.50, np.zeros(n_field, dtype=np.int32))

    # 2) ~75,000 tight OB micro-cluster stars packed inside feathery ice-blue OB complexes (tier 0/1)
    n_ob = 75000
    ox_s, oy_s = sample_coords_ss(prob_ob_flat, n_ob)
    o_temp = rng.uniform(0.0, 1.0, size=n_ob)
    o_col = np.empty((n_ob, 3), dtype=np.float32)
    m_o1 = o_temp < 0.62
    m_o2 = (o_temp >= 0.62) & (o_temp < 0.92)
    m_o3 = o_temp >= 0.92
    o_col[m_o1] = [0.72, 0.88, 1.00]  # Ice-blue OB
    o_col[m_o2] = [0.95, 0.98, 1.00]  # Crisp white
    o_col[m_o3] = [0.85, 0.95, 1.00]  # Pale cyan-white
    o_int = rng.uniform(0.28, 0.84, size=n_ob).astype(np.float32)
    o_tiers = np.where(rng.uniform(0.0, 1.0, size=n_ob) < 0.80, 0, 1).astype(np.int32)
    append_stars(ox_s, oy_s, o_col, o_int, 0.45, o_tiers)

    # 3) ~30,000 delicate cream-gold bulge stars (tier 0, kept subtle so core stays unclipped)
    n_bulge = 30000
    bx_s, by_s = sample_coords_ss(prob_bulge_flat, n_bulge)
    b_col = np.tile(np.array([1.00, 0.92, 0.80], dtype=np.float32), (n_bulge, 1))
    b_int = rng.uniform(0.05, 0.16, size=n_bulge).astype(np.float32)
    append_stars(bx_s, by_s, b_col, b_int, 0.50, np.zeros(n_bulge, dtype=np.int32))

    # 4) ~3,500 bright giant / supergiant beacon stars across arms & outer disc (tier 2/3)
    n_beacons = 3500
    gx_s, gy_s = sample_coords_ss(prob_arm_flat, n_beacons)
    g_temp = rng.uniform(0.0, 1.0, size=n_beacons)
    g_col = np.empty((n_beacons, 3), dtype=np.float32)
    m_g1 = g_temp < 0.45
    m_g2 = (g_temp >= 0.45) & (g_temp < 0.80)
    m_g3 = g_temp >= 0.80
    g_col[m_g1] = [0.76, 0.90, 1.00]  # Ice-blue supergiant
    g_col[m_g2] = [1.00, 0.99, 0.97]  # Pure white
    g_col[m_g3] = [1.00, 0.86, 0.64]  # Warm gold giant
    g_int = rng.uniform(0.45, 0.90, size=n_beacons).astype(np.float32)
    g_tiers = np.where(rng.uniform(0.0, 1.0, size=n_beacons) < 0.55, 2, 3).astype(np.int32)
    append_stars(gx_s, gy_s, g_col, g_int, 0.40, g_tiers)

    star_x_ss = np.concatenate(all_x)
    star_y_ss = np.concatenate(all_y)
    star_rgba = np.concatenate(all_rgba, axis=0)
    star_tier = np.concatenate(all_tier)

    print("Rendering 8x supersampled tiles (32,768 x 32,768 -> 4,096 x 4,096) ...")
    rgb, alpha = render_supersampled_8x(rgb, alpha, star_x_ss, star_y_ss, star_rgba, star_tier)

    rgba = np.empty((SIZE, SIZE, 4), dtype=np.uint8)
    rgba[:, :, :3] = np.clip(rgb * 255.0 + 0.5, 0.0, 255.0).astype(np.uint8)
    rgba[:, :, 3] = np.clip(alpha * 255.0 + 0.5, 0.0, 255.0).astype(np.uint8)
    rgba[rgba[:, :, 3] == 0, :3] = 0

    print(f"Saving {OUTPUT_PATH} ...")
    out_im = Image.fromarray(rgba, mode="RGBA")
    out_im.save(OUTPUT_PATH, format="PNG", optimize=False, compress_level=6)

    c0, c1 = SIZE // 2 - 200, SIZE // 2 + 200
    ctr = rgba[c0:c1, c0:c1, :3]
    dense_1k = np.asarray(dense_im, dtype=np.float32)
    out_1k = np.asarray(out_im.resize((1024, 1024), resample=Image.Resampling.BILINEAR), dtype=np.float32)
    corr = float(np.corrcoef(dense_1k.ravel(), out_1k[:, :, :3].mean(axis=2).ravel())[0, 1])

    print(f"Done in {time.time() - t_start:.1f}s")
    print(f"Size: {out_im.size}, Mode: {out_im.mode}")
    print(f"Center 400x400 mean RGB: {ctr.mean(axis=(0, 1)).round(2)}")
    print(f"Center 400x400 p95 RGB:  {np.percentile(ctr, 95, axis=(0, 1)).round(1)}")
    print(f"Center 400x400 % == 255: {(ctr == 255).mean() * 100.0:.3f}%")
    print(f"Correlation with galaxy_dense.bmp: {corr:.4f}")


if __name__ == "__main__":
    generate_galaxy_4k()
