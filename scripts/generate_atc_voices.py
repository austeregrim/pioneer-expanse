#!/usr/bin/env python3
"""Generate multi-voice Station Air Traffic Control (ATC) docking, undocking, and denial clips.

Synthesizes 12 distinct English neural controller voices across:
  - approved (4 variants): data/sounds/Voice/atc/atc_vXX_approved_0Y.ogg
  - undock   (4 variants): data/sounds/Voice/atc/atc_vXX_undock_0Y.ogg
  - denied   (2 variants): data/sounds/Voice/atc/atc_vXX_denied_0Y.ogg

Applies VHF aerospace radio bandpass + compression + carrier hiss + opening/closing PTT
squelch clicks, and exports 22.05 kHz mono Ogg Vorbis files.
"""

from pathlib import Path
import argparse
import asyncio
import math
import os
import random
import struct
import subprocess
import tempfile
import wave

import certifi
import edge_tts

if os.environ.get("SSL_CERT_FILE"):
    certifi.where = lambda: os.environ["SSL_CERT_FILE"]

REPO_ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = REPO_ROOT / "data" / "sounds" / "Voice" / "atc"
SAMPLE_RATE = 22050

# 12 distinct English voices (6 male, 6 female across diverse accents; excludes en-US-AvaNeural)
ATC_VOICES = [
    ("v01", "en-GB-RyanNeural", "+0%", "-2Hz"),
    ("v02", "en-GB-SoniaNeural", "+0%", "-1Hz"),
    ("v03", "en-US-AndrewNeural", "-2%", "-2Hz"),
    ("v04", "en-US-MichelleNeural", "+2%", "+0Hz"),
    ("v05", "en-AU-WilliamMultilingualNeural", "+0%", "-2Hz"),
    ("v06", "en-AU-NatashaNeural", "+0%", "-1Hz"),
    ("v07", "en-IE-ConnorNeural", "-1%", "-2Hz"),
    ("v08", "en-IE-EmilyNeural", "+1%", "+0Hz"),
    ("v09", "en-IN-PrabhatNeural", "-2%", "-2Hz"),
    ("v10", "en-IN-NeerjaNeural", "+0%", "-1Hz"),
    ("v11", "en-ZA-LukeNeural", "-2%", "-3Hz"),
    ("v12", "en-CA-ClaraNeural", "+1%", "+0Hz"),
]

CATEGORIES = {
    "approved": [
        ("01", "Docking clearance approved. Please observe local laws and port regulations."),
        ("02", "Docking clearance approved. Maintain safe approach speed and watch for outbound traffic."),
        ("03", "Docking clearance approved. Proceed to your assigned bay. Welcome to the station, Commander."),
        ("04", "Docking clearance approved. Keep your transponder active and clear the approach corridor promptly."),
    ],
    "undock": [
        ("01", "Departure clearance approved. Clamps released. Clear the corridor and fly safe, Commander."),
        ("02", "Launch authorized. Maintain speed limits within the control zone and watch for inbound traffic."),
        ("03", "Undocking sequence initiated. You are cleared for departure. Good journey, Commander."),
        ("04", "Pad release confirmed. Proceed through the departure lane. Safe travels, Commander."),
    ],
    "denied": [
        ("01", "Negative, Commander. Docking clearance denied. Verify approach range and port regulations."),
        ("02", "Station Control. Unable to approve docking request. Check transponder status and stand by."),
    ],
}


def _write_mono_wav(path: Path, samples: list[float]) -> None:
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(SAMPLE_RATE)
        frames = bytearray()
        for s in samples:
            v = max(-1.0, min(1.0, s))
            frames += struct.pack("<h", int(v * 32767.0))
        wf.writeframes(frames)


def generate_squelch_wavs(tmp: Path) -> tuple[Path, Path]:
    """Synthesize crisp PTT open and close radio squelch clicks + static bursts."""
    rng = random.Random(4242)

    # Opening squelch (~90 ms): sharp PTT transient + decaying band-limited static
    n_open = int(SAMPLE_RATE * 0.090)
    open_samples: list[float] = []
    lp = 0.0
    hp_prev = 0.0
    hp_out = 0.0
    for i in range(n_open):
        t = i / SAMPLE_RATE
        white = rng.uniform(-1.0, 1.0)
        # Simple bandpass feel
        lp = lp + 0.38 * (white - lp)
        hp_out = 0.72 * (hp_out + lp - hp_prev)
        hp_prev = lp

        env = math.exp(-t * 36.0)
        click = math.sin(2.0 * math.pi * 1850.0 * t) * math.exp(-t * 140.0) * 0.25
        # Soft fade-in over first 2 ms
        fade_in = min(1.0, t / 0.002)
        sample = fade_in * (hp_out * env * 0.42 + click)
        open_samples.append(sample)

    open_path = tmp / "squelch_open.wav"
    _write_mono_wav(open_path, open_samples)

    # Closing squelch (~105 ms): short static burst + crisp squelch gate snap-off
    n_close = int(SAMPLE_RATE * 0.105)
    close_samples: list[float] = []
    lp = 0.0
    hp_prev = 0.0
    hp_out = 0.0
    for i in range(n_close):
        t = i / SAMPLE_RATE
        white = rng.uniform(-1.0, 1.0)
        lp = lp + 0.35 * (white - lp)
        hp_out = 0.75 * (hp_out + lp - hp_prev)
        hp_prev = lp

        if t < 0.065:
            env = 0.55 + 0.45 * (t / 0.065)
        else:
            env = math.exp(-(t - 0.065) * 85.0)
        chirp = math.sin(2.0 * math.pi * 1450.0 * t) * math.exp(-max(0.0, t - 0.055) * 110.0) * 0.15
        sample = hp_out * env * 0.38 + (chirp if t >= 0.055 else 0.0)
        close_samples.append(sample)

    close_path = tmp / "squelch_close.wav"
    _write_mono_wav(close_path, close_samples)
    return open_path, close_path


async def synthesize_raw(text: str, voice: str, rate: str, pitch: str, mp3_path: Path) -> None:
    for attempt in range(4):
        try:
            comm = edge_tts.Communicate(text, voice, rate=rate, pitch=pitch)
            await comm.save(str(mp3_path))
            return
        except Exception:
            if attempt == 3:
                raise
            await asyncio.sleep(1.0 * (2 ** attempt))


def process_radio_clip(mp3_path: Path, open_wav: Path, close_wav: Path, ogg_path: Path, tmp: Path, tag: str) -> None:
    """Apply VHF radio bandpass, mix subtle carrier hiss, wrap with PTT squelch, and encode Ogg."""
    speech_wav = tmp / f"{tag}_speech.wav"
    # 1. Decode speech, trim dead silence, apply VHF bandpass + compression
    subprocess.run(
        [
            "ffmpeg",
            "-y",
            "-loglevel",
            "error",
            "-i",
            str(mp3_path),
            "-af",
            (
                "silenceremove=start_periods=1:start_silence=0.02:start_threshold=-45dB,"
                "areverse,"
                "silenceremove=start_periods=1:start_silence=0.02:start_threshold=-45dB,"
                "areverse,"
                "highpass=f=320,"
                "lowpass=f=3200,"
                "equalizer=f=1450:t=q:w=1.2:g=3.5,"
                "acompressor=threshold=-20dB:ratio=4:attack=5:release=80,"
                "apad=pad_dur=0.02"
            ),
            "-ar",
            str(SAMPLE_RATE),
            "-ac",
            "1",
            str(speech_wav),
        ],
        check=True,
    )

    # 2. Mix subtle continuous VHF carrier hiss under speech, normalize speech loudness BEFORE squelch concat
    # so squelch click peaks never suppress speech loudness, then limit cleanly.
    filter_complex = (
        f"anoisesrc=color=pink:sample_rate={SAMPLE_RATE}:amplitude=0.018,"
        "highpass=f=450,lowpass=f=3400[hiss];"
        "[1:a][hiss]amix=inputs=2:duration=first:weights=1 0.8,"
        "loudnorm=I=-14.5:TP=-1.5:LRA=6[tx];"
        "[0:a][tx][2:a]concat=n=3:v=0:a=1,"
        "alimiter=limit=0.92:level=disabled[out]"
    )
    subprocess.run(
        [
            "ffmpeg",
            "-y",
            "-loglevel",
            "error",
            "-i",
            str(open_wav),
            "-i",
            str(speech_wav),
            "-i",
            str(close_wav),
            "-filter_complex",
            filter_complex,
            "-map",
            "[out]",
            "-ar",
            str(SAMPLE_RATE),
            "-ac",
            "1",
            "-c:a",
            "libvorbis",
            "-q:a",
            "5",
            str(ogg_path),
        ],
        check=True,
    )


async def generate_all(categories: list[str], skip_existing: bool = False) -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    sem = asyncio.Semaphore(3)

    with tempfile.TemporaryDirectory() as tmpdir:
        tmp = Path(tmpdir)
        open_wav, close_wav = generate_squelch_wavs(tmp)

        async def run_one(vid: str, voice: str, rate: str, pitch: str, cat: str, fid: str, text: str) -> None:
            tag = f"{vid}_{cat}_{fid}"
            mp3_path = tmp / f"{tag}.mp3"
            ogg_path = OUT_DIR / f"atc_{vid}_{cat}_{fid}.ogg"
            if skip_existing and ogg_path.exists():
                return
            async with sem:
                await synthesize_raw(text, voice, rate, pitch, mp3_path)
            await asyncio.to_thread(process_radio_clip, mp3_path, open_wav, close_wav, ogg_path, tmp, tag)
            print(f"Generated {ogg_path.name} ({voice})")

        tasks = [
            run_one(vid, voice, rate, pitch, cat, fid, text)
            for cat in categories
            for vid, voice, rate, pitch in ATC_VOICES
            for fid, text in CATEGORIES[cat]
        ]
        await asyncio.gather(*tasks)

    print(f"Completed {len(tasks)} ATC voice clips in {OUT_DIR}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--only",
        nargs="+",
        choices=list(CATEGORIES.keys()),
        default=list(CATEGORIES.keys()),
        help="Categories to generate (default: all)",
    )
    parser.add_argument(
        "--skip-existing",
        action="store_true",
        help="Skip clips whose output .ogg already exists",
    )
    args = parser.parse_args()
    asyncio.run(generate_all(args.only, skip_existing=args.skip_existing))
