#!/usr/bin/env python3
"""
Standalone Storyline & InterCast News Simulator CLI (Plan N)

Reads a real Pioneer save file (gzipped CBOR) or generates a synthetic galaxy,
hydrates the actual unmodified Lua PoliticsEngine / PoliticalStoryArcs /
InterCastWriter / InterCast modules, and traces full multi-beat storylines
and InterCast dispatches out-of-game.

Examples:
  ./scripts/storyline_sim.py --list-factions
  ./scripts/storyline_sim.py --faction "Draco Collective" --days 120 --show-meta
  ./scripts/storyline_sim.py --save ~/.local/share/pioneer/savefiles/_exit --days 90 --mode wire
  ./scripts/storyline_sim.py --faction "Solar Federation" --player-help "Solar Federation" --out report.md
"""

import argparse
import gzip
import os
import subprocess
import sys
import tempfile
from pathlib import Path

try:
    import cbor2
except ImportError:
    cbor2 = None


SYNTHETIC_FACTIONS = [
    {"name": "Solar Federation", "govtype": "EARTHDEMOC", "isMajor": True, "hasHomeworld": True, "homeworld": {"sectorX": 0, "sectorY": 0, "sectorZ": 0, "systemIndex": 0}},
    {"name": "Commonwealth of Independent Worlds", "govtype": "CISLIBDEM", "isMajor": True, "hasHomeworld": True, "homeworld": {"sectorX": -1, "sectorY": 0, "sectorZ": 1, "systemIndex": 0}},
    {"name": "Draco Collective", "govtype": "CORPORATE", "isMajor": True, "hasHomeworld": True, "homeworld": {"sectorX": 1, "sectorY": 2, "sectorZ": -1, "systemIndex": 0}},
    {"name": "Helios Enclave", "govtype": "MILDICT1", "isMajor": True, "hasHomeworld": True, "homeworld": {"sectorX": -2, "sectorY": 1, "sectorZ": 0, "systemIndex": 0}},
    {"name": "Silver Republic", "govtype": "EMPIRERULE", "isMajor": True, "hasHomeworld": True, "homeworld": {"sectorX": 2, "sectorY": -1, "sectorZ": 1, "systemIndex": 0}},
    {"name": "Free Syndicate", "govtype": "COMMUNIST", "isMajor": True, "hasHomeworld": True, "homeworld": {"sectorX": 0, "sectorY": -2, "sectorZ": 1, "systemIndex": 0}},
    {"name": "Aegis Minor", "govtype": "CISLIBDEM", "isMajor": False, "parentFaction": "Solar Federation", "hasHomeworld": True, "homeworld": {"sectorX": 0, "sectorY": 1, "sectorZ": 0, "systemIndex": 0}},
    {"name": "Vanguard Junta", "govtype": "MILDICT2", "isMajor": False, "parentFaction": "Helios Enclave", "hasHomeworld": True, "homeworld": {"sectorX": -2, "sectorY": 2, "sectorZ": 0, "systemIndex": 0}},
    {"name": "Draco Mining Ltd", "govtype": "CORPORATE", "isMajor": False, "parentFaction": "Draco Collective", "hasHomeworld": True, "homeworld": {"sectorX": 1, "sectorY": 3, "sectorZ": -1, "systemIndex": 0}},
    {"name": "Silver Duchy", "govtype": "EMPIRERULE", "isMajor": False, "parentFaction": "Silver Republic", "hasHomeworld": True, "homeworld": {"sectorX": 3, "sectorY": -1, "sectorZ": 1, "systemIndex": 0}},
]


def decode_pioneer_lua(val, active_refs=None):
    """Recursively decode Pioneer's Serializer {ref, table} and cpp_class objects."""
    if active_refs is None:
        active_refs = set()
    if isinstance(val, dict):
        if "cpp_class" in val:
            cls = val.get("cpp_class")
            inner = val.get("inner")
            if cls == "SystemPath" and isinstance(inner, list) and len(inner) >= 4:
                return {
                    "sectorX": int(inner[0]),
                    "sectorY": int(inner[1]),
                    "sectorZ": int(inner[2]),
                    "systemIndex": int(inner[3]),
                }
            return inner
        if "ref" in val and "table" in val and isinstance(val["table"], list):
            ref_id = val["ref"]
            if ref_id in active_refs:
                return None
            active_refs.add(ref_id)
            tbl = val["table"]
            out = {}
            is_array = True
            expected_idx = 1
            for i in range(0, len(tbl) - 1, 2):
                k = decode_pioneer_lua(tbl[i], active_refs)
                v = decode_pioneer_lua(tbl[i + 1], active_refs)
                if k is not None and v is not None:
                    if not isinstance(k, (str, int, float, bool)):
                        continue
                    out[k] = v
                    if not (isinstance(k, (int, float)) and int(k) == expected_idx and float(k) == expected_idx):
                        is_array = False
                    else:
                        expected_idx += 1
            active_refs.remove(ref_id)
            if is_array and len(out) > 0:
                return [out[idx] for idx in range(1, expected_idx)]
            return out
        return {k: decode_pioneer_lua(v, active_refs) for k, v in val.items()}
    if isinstance(val, list):
        return [decode_pioneer_lua(x, active_refs) for x in val]
    return val


def to_lua_literal(val, indent=0):
    """Serialize a Python dict/list/primitive to valid Lua 5.2.2 literal syntax."""
    pad = "\t" * indent
    if val is None:
        return "nil"
    if isinstance(val, bool):
        return "true" if val else "false"
    if isinstance(val, (int, float)):
        if isinstance(val, float) and val.is_integer() and abs(val) < 2**52:
            return str(int(val))
        return repr(val)
    if isinstance(val, str):
        escaped = (
            val.replace("\\", "\\\\")
            .replace('"', '\\"')
            .replace("\n", "\\n")
            .replace("\r", "\\r")
        )
        return f'"{escaped}"'
    if isinstance(val, list):
        if not val:
            return "{}"
        parts = [f"{pad}\t{to_lua_literal(item, indent + 1)}," for item in val]
        return "{\n" + "\n".join(parts) + f"\n{pad}}}"
    if isinstance(val, dict):
        if not val:
            return "{}"
        parts = []
        for k, v in val.items():
            if v is None:
                continue
            if isinstance(k, (int, float)):
                k_str = f"[{int(k) if float(k).is_integer() else repr(k)}]"
            else:
                k_str = f"[{to_lua_literal(str(k))}]"
            parts.append(f"{pad}\t{k_str} = {to_lua_literal(v, indent + 1)},")
        return "{\n" + "\n".join(parts) + f"\n{pad}}}"
    return "nil"


def find_latest_save():
    save_dir = Path.home() / ".local" / "share" / "pioneer" / "savefiles"
    if not save_dir.is_dir():
        return None
    candidates = [
        p for p in save_dir.iterdir()
        if p.is_file() and not p.name.endswith(".zip")
    ]
    if not candidates:
        return None
    candidates.sort(key=lambda p: p.stat().st_mtime, reverse=True)
    return candidates[0]


def load_save_snapshot(save_path: Path):
    if cbor2 is None:
        raise RuntimeError("Python package 'cbor2' is required to read Pioneer save files (or pass --synthetic).")
    with gzip.open(save_path, "rb") as f:
        raw = cbor2.load(f)

    sim_time = float(raw.get("time", 900000000.0))
    lm_raw = raw.get("lua_modules_json") or {}
    pe_raw = None
    if isinstance(lm_raw, dict) and isinstance(lm_raw.get("table"), list):
        tbl = lm_raw["table"]
        for i in range(0, len(tbl) - 1, 2):
            if tbl[i] == "PoliticsEngine":
                pe_raw = tbl[i + 1]
                break
    pe_state = decode_pioneer_lua(pe_raw) if pe_raw is not None else None

    factions = []
    if isinstance(pe_state, dict) and isinstance(pe_state.get("factions"), dict):
        for fname, fdata in sorted(pe_state["factions"].items()):
            if not isinstance(fdata, dict):
                continue
            hw_meta = fdata.get("homeworldMeta") or {}
            hw_path = fdata.get("homeworldPath")
            if not hw_path and isinstance(fdata.get("homeworldKey"), str):
                parts = fdata["homeworldKey"].split(",")
                if len(parts) >= 4:
                    try:
                        hw_path = {
                            "sectorX": int(parts[0]),
                            "sectorY": int(parts[1]),
                            "sectorZ": int(parts[2]),
                            "systemIndex": int(parts[3]),
                        }
                    except ValueError:
                        hw_path = None
            factions.append({
                "name": fname,
                "govtype": hw_meta.get("govType") or "CISLIBDEM",
                "isMajor": bool(fdata.get("isMajor")),
                "parentFaction": fdata.get("parentFaction"),
                "hasHomeworld": hw_path is not None,
                "homeworld": hw_path,
            })

    if not factions:
        factions = SYNTHETIC_FACTIONS

    return {
        "sourceLabel": str(save_path),
        "time": sim_time,
        "factions": factions,
        "politicsState": pe_state,
    }


def main():
    parser = argparse.ArgumentParser(description="Standalone Pioneer: Expanse Storyline & InterCast Simulator")
    parser.add_argument("--save", type=str, default=None, help="Path to a Pioneer save file (defaults to newest save)")
    parser.add_argument("--synthetic", action="store_true", help="Use a clean synthetic galaxy instead of a save file")
    parser.add_argument("--days", type=int, default=120, help="Number of in-game days to simulate (default: 120)")
    parser.add_argument("--faction", type=str, default="", help="Filter traces & wire to a faction (substring match)")
    parser.add_argument("--mode", choices=["arcs", "wire", "both"], default="both", help="Output mode (default: both)")
    parser.add_argument("--show-meta", action="store_true", help="Show hidden engine stats, traits, motives, and strain")
    parser.add_argument("--player-help", type=str, default="", help="Simulate active player support for this faction")
    parser.add_argument("--list-factions", action="store_true", help="List all factions in the save/snapshot and exit")
    parser.add_argument("--out", type=str, default="", help="Write Markdown report to file path")
    args = parser.parse_args()

    repo_root = Path(__file__).resolve().parent.parent
    runner = repo_root / "scripts" / "storyline_sim_runner.lua"
    if not runner.exists():
        print(f"Error: runner not found at {runner}", file=sys.stderr)
        return 1

    if args.synthetic:
        snapshot = {
            "sourceLabel": "Synthetic Galaxy",
            "time": 900000000.0,
            "factions": SYNTHETIC_FACTIONS,
            "politicsState": None,
        }
    else:
        save_path = Path(args.save).expanduser() if args.save else find_latest_save()
        if save_path and save_path.is_file():
            snapshot = load_save_snapshot(save_path)
        else:
            print("No save file found; falling back to synthetic galaxy.", file=sys.stderr)
            snapshot = {
                "sourceLabel": "Synthetic Galaxy (fallback)",
                "time": 900000000.0,
                "factions": SYNTHETIC_FACTIONS,
                "politicsState": None,
            }

    config = {
        "days": args.days,
        "factionFilter": args.faction,
        "mode": args.mode,
        "showMeta": bool(args.show_meta),
        "playerHelpFaction": args.player_help,
        "listFactions": bool(args.list_factions),
        "outPath": args.out,
    }

    with tempfile.NamedTemporaryFile("w", suffix="_snap.lua", delete=False, encoding="utf-8") as sf:
        sf.write("return " + to_lua_literal(snapshot) + "\n")
        snap_file = sf.name

    with tempfile.NamedTemporaryFile("w", suffix="_cfg.lua", delete=False, encoding="utf-8") as cf:
        cf.write("return " + to_lua_literal(config) + "\n")
        cfg_file = cf.name

    try:
        proc = subprocess.run(
            ["lua", str(runner), snap_file, cfg_file],
            cwd=str(repo_root),
            check=False,
        )
        return proc.returncode
    finally:
        for p in (snap_file, cfg_file):
            try:
                os.unlink(p)
            except OSError:
                pass


if __name__ == "__main__":
    sys.exit(main())
