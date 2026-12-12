#!/usr/bin/env python3
"""Prepare native icon resources from the selected PNG or the historical SVG trials."""
from __future__ import annotations

import argparse
import pathlib
import re
import shutil
import struct
import subprocess
import tempfile

SIZES = (16, 32, 48, 64, 128, 256, 512, 1024)
ICNS_TYPES = {16: b"icp4", 32: b"icp5", 64: b"icp6", 128: b"ic07", 256: b"ic08", 512: b"ic09", 1024: b"ic10"}
IDS = ("candidate-1", "candidate-2", "candidate-3")


def extract_candidates(html_path: pathlib.Path) -> dict[str, str]:
    html = html_path.read_text(encoding="utf-8")
    groups = re.findall(r'<g\s+id="icon([123])">(.*?)</g>', html, re.DOTALL)
    if len(groups) != 3 or {number for number, _ in groups} != {"1", "2", "3"}:
        raise ValueError("classroom trial must contain icon1, icon2, and icon3 SVG groups")
    return {
        f"candidate-{number}": f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 96 96">{body}</svg>\n'
        for number, body in groups
    }


def render_png(svg: str, size: int) -> bytes:
    renderer = shutil.which("rsvg-convert")
    if not renderer:
        raise RuntimeError("rsvg-convert is required to rasterize SVG icons")
    result = subprocess.run(
        [renderer, "--format", "png", "--width", str(size), "--height", str(size)],
        input=svg.encode(), stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False,
    )
    if result.returncode:
        raise RuntimeError(result.stderr.decode(errors="replace"))
    if not result.stdout.startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError("SVG renderer did not produce PNG data")
    return result.stdout


def make_icns(pngs: dict[int, bytes]) -> bytes:
    if shutil.which("iconutil"):
        with tempfile.TemporaryDirectory() as temporary:
            iconset = pathlib.Path(temporary) / "InkMate.iconset"
            iconset.mkdir()
            for logical_size in (16, 32, 128, 256, 512):
                for scale, suffix in ((1, ""), (2, "@2x")):
                    name = f"icon_{logical_size}x{logical_size}{suffix}.png"
                    (iconset / name).write_bytes(pngs[logical_size * scale])
            icon_file = iconset.with_suffix(".icns")
            subprocess.run(["iconutil", "-c", "icns", str(iconset), "-o", str(icon_file)], check=True)
            return icon_file.read_bytes()
    chunks = []
    for size, data in pngs.items():
        kind = ICNS_TYPES.get(size)
        if kind:
            chunks.append(kind + struct.pack(">I", len(data) + 8) + data)
    body = b"".join(chunks)
    return b"icns" + struct.pack(">I", len(body) + 8) + body


def make_ico(pngs: dict[int, bytes]) -> bytes:
    ico_pngs = {size: data for size, data in pngs.items() if size <= 256}
    directory = bytearray(b"\x00\x00\x01\x00" + struct.pack("<H", len(ico_pngs)))
    offset = 6 + 16 * len(ico_pngs)
    frames = []
    for size, data in ico_pngs.items():
        dimension = 0 if size == 256 else size
        directory.extend(struct.pack("<BBBBHHII", dimension, dimension, 0, 0, 1, 32, len(data), offset))
        frames.append(data)
        offset += len(data)
    return bytes(directory) + b"".join(frames)


def write_package(svg: str, candidate: str, output: pathlib.Path) -> None:
    output.mkdir(parents=True, exist_ok=True)
    (output / "InkMate.svg").write_text(svg, encoding="utf-8")
    (output / "inkmate.svg").write_text(svg, encoding="utf-8")
    pngs = {size: render_png(svg, size) for size in SIZES}
    icons = output / "hicolor"
    (icons / "scalable/apps").mkdir(parents=True, exist_ok=True)
    shutil.copyfile(output / "inkmate.svg", icons / "scalable/apps/inkmate.svg")
    (output / "candidate.txt").write_text(candidate + "\n", encoding="utf-8")
    write_native_icons(pngs, output)


def write_native_icons(pngs: dict[int, bytes], output: pathlib.Path) -> None:
    output.mkdir(parents=True, exist_ok=True)
    (output / "InkMate.icns").write_bytes(make_icns(pngs))
    (output / "InkMate.ico").write_bytes(make_ico(pngs))
    icons = output / "hicolor"
    for size, data in pngs.items():
        target = icons / f"{size}x{size}/apps/inkmate.png"
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)


def verify_package(output: pathlib.Path) -> None:
    icns = (output / "InkMate.icns").read_bytes()
    if icns[:4] != b"icns" or struct.unpack(">I", icns[4:8])[0] != len(icns):
        raise ValueError("invalid ICNS header or total length")
    chunks = set()
    offset = 8
    while offset < len(icns):
        kind, length = icns[offset:offset + 4], struct.unpack(">I", icns[offset + 4:offset + 8])[0]
        if length < 8 or offset + length > len(icns):
            raise ValueError("invalid ICNS chunk length")
        chunks.add(kind)
        offset += length
    apple_types = {b"ic04", b"ic05", b"ic11", b"ic12", b"ic07", b"ic08", b"ic09", b"ic10"}
    if not (apple_types <= chunks or set(ICNS_TYPES.values()) <= chunks):
        raise ValueError("ICNS is missing a required 16–1024 px representation")
    ico = (output / "InkMate.ico").read_bytes()
    if ico[:4] != b"\x00\x00\x01\x00":
        raise ValueError("invalid ICO header")
    count = struct.unpack("<H", ico[4:6])[0]
    entries = list(struct.iter_unpack("<BBBBHHII", ico[6:6 + 16 * count]))
    sizes = {entry[0] or 256 for entry in entries}
    if len(entries) != count or sizes != {size for size in SIZES if size <= 256}:
        raise ValueError("ICO is missing a required 16–256 px representation")
    for size in SIZES:
        data = (output / f"hicolor/{size}x{size}/apps/inkmate.png").read_bytes()
        if not data.startswith(b"\x89PNG\r\n\x1a\n") or struct.unpack(">II", data[16:24]) != (size, size):
            raise ValueError(f"invalid Ubuntu PNG at {size} px")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--png", type=pathlib.Path, help="selected square PNG master (requires ImageMagick)")
    source.add_argument("--source", type=pathlib.Path, help="trial HTML containing all three candidates")
    source.add_argument("--svg", type=pathlib.Path, help="one explicitly selected SVG master")
    parser.add_argument("--candidate", choices=IDS, help="candidate to extract from --source")
    parser.add_argument("--output", type=pathlib.Path, required=True)
    args = parser.parse_args()
    if args.candidate and not args.source:
        parser.error("--candidate requires --source")
    if args.png:
        if not shutil.which("iconutil"):
            parser.error("generate the production PNG derivatives on macOS with iconutil")
        pngs = {size: subprocess.check_output([
            "magick", str(args.png), "-filter", "Lanczos", "-resize", f"{size}x{size}",
            "-strip", "-depth", "8", "PNG32:-",
        ]) for size in SIZES}
        write_native_icons(pngs, args.output)
        verify_package(args.output)
        return 0
    if args.svg:
        candidates = {"selected-master": args.svg.read_text(encoding="utf-8")}
    else:
        candidates = extract_candidates(args.source)
        if args.candidate:
            candidates = {args.candidate: candidates[args.candidate]}
    for name, svg in candidates.items():
        destination = args.output / name if len(candidates) > 1 else args.output
        write_package(svg, name, destination)
        verify_package(destination)
        print(f"prepared {name}: {destination.resolve()} (PNG/ICO/ICNS 16,32,48,64,128,256,512,1024)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
