"""Procedural Shot Renderer: deterministic CPU frames + ffmpeg encode.

No generative model. A shot plan says what to draw and how it moves; this
module draws every frame with Pillow and encodes with ffmpeg. The same plan
always produces the same frames: dot positions and phases come from a seeded
random generator, motion is pure linear interpolation, and no wall-clock
time enters the render anywhere.
"""

from __future__ import annotations

import hashlib
import json
import math
import os
import random
import shutil
import subprocess
import time
from typing import Iterator

import numpy as np
from PIL import Image, ImageDraw, ImageFont

from .domain import lerp, resolve_element, total_duration, validate_plan

__all__ = ["RenderError", "encode_frames", "render_frames", "render_plan", "status"]

_FONT_CANDIDATES = [
    "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
]


class RenderError(RuntimeError):
    """Rendering or encoding failed; the message carries the cause."""


def _hex_rgb(color: str) -> tuple[int, int, int]:
    color = color.lstrip("#")
    return (int(color[0:2], 16), int(color[2:4], 16), int(color[4:6], 16))


def _load_font(size: int, bold: bool) -> tuple[ImageFont.FreeTypeFont | ImageFont.ImageFont, str]:
    for path in _FONT_CANDIDATES:
        if ("Bold" in path) != bold:
            continue
        try:
            return ImageFont.truetype(path, size), path
        except OSError:
            continue
    for path in _FONT_CANDIDATES:
        try:
            return ImageFont.truetype(path, size), path
        except OSError:
            continue
    return ImageFont.load_default(), "default"


def _gradient_image(width: int, height: int, top: str, bottom: str) -> Image.Image:
    t = np.array(_hex_rgb(top), dtype=np.float32)
    b = np.array(_hex_rgb(bottom), dtype=np.float32)
    u = np.linspace(0.0, 1.0, height, dtype=np.float32)[:, None, None]
    rows = (t * (1.0 - u) + b * u).astype(np.uint8)
    arr = np.repeat(rows, width, axis=1)
    return Image.fromarray(arr, mode="RGB")


def _dots_table(el: dict) -> list[dict]:
    rng = random.Random(el["seed"])
    x, y, w, h = el["area"]
    lo, hi = el["size"]
    dots = []
    for _ in range(el["count"]):
        dots.append({
            "x0": x + rng.random() * w,
            "y0": y + rng.random() * h,
            "r": lo + rng.random() * (hi - lo),
            "phase": rng.random(),
            "base": rng.uniform(0.5, 1.0),
        })
    return dots


def _draw_shape(draw: ImageDraw.ImageDraw, el: dict, t: float, duration: float,
                dots: list[dict] | None) -> None:
    etype = el["type"]
    if etype == "rect":
        x, y, w, h = el["x"], el["y"], el["w"], el["h"]
        kw: dict = {"fill": _hex_rgb(el["fill"])}
        if "outline" in el:
            kw["outline"] = _hex_rgb(el["outline"])
            kw["width"] = el.get("outline_width", 1)
        draw.rectangle([x, y, x + w, y + h], **kw)
    elif etype == "ellipse":
        x, y, w, h = el["x"], el["y"], el["w"], el["h"]
        draw.ellipse([x, y, x + w, y + h], fill=_hex_rgb(el["fill"]))
    elif etype == "polygon":
        draw.polygon([(p[0], p[1]) for p in el["points"]], fill=_hex_rgb(el["fill"]))
    elif etype == "text":
        font, _ = _load_font(el["size"], el.get("font", "regular") == "bold")
        draw.text((el["x"], el["y"]), el["text"], fill=_hex_rgb(el["fill"]),
                  font=font, anchor=el.get("anchor", "mm"))
    elif etype == "dots":
        assert dots is not None
        dx, dy = el["drift"]
        ax, ay, aw, ah = el["area"]
        fill = _hex_rgb(el["fill"])
        for d in dots:
            px = ax + (d["x0"] - ax + dx * t) % aw
            py = ay + (d["y0"] - ay + dy * t) % ah
            tw = 0.65 + 0.35 * math.sin(2.0 * math.pi * (0.5 * t + d["phase"]))
            a = max(0.0, min(1.0, d["base"] * tw * el.get("alpha", 1.0)))
            r = d["r"]
            draw.ellipse([px - r, py - r, px + r, py + r],
                         fill=fill + (int(a * 255),))


def _scene_frame(plan: dict, scene: dict, t: float, gradient: Image.Image | None,
                 dots_tables: dict[int, list[dict]]) -> Image.Image:
    width, height = plan["width"], plan["height"]
    duration = scene["duration_s"]
    if gradient is not None:
        frame = gradient.copy()
    else:
        frame = Image.new("RGB", (width, height), _hex_rgb(scene["background"]))
    overlay = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    draw_rgb = ImageDraw.Draw(frame)
    draw_rgba = ImageDraw.Draw(overlay)
    for i, el in enumerate(scene["elements"]):
        if el["type"] == "gradient":
            continue
        resolved = resolve_element(el, t, duration)
        alpha = resolved["alpha"]
        target = draw_rgb if alpha >= 0.999 else draw_rgba
        if alpha < 0.999 and el["type"] in ("rect", "ellipse", "polygon", "text"):
            # Re-draw on the overlay with alpha applied: temporarily patch
            # the resolved fill through the RGBA path by drawing with an
            # alpha-bearing fill. _draw_shape uses plain fills, so handle
            # the faded shapes here directly.
            _draw_faded(target, resolved)
        elif el["type"] == "dots":
            _draw_shape(draw_rgba, resolved, t, duration, dots_tables[i])
        else:
            _draw_shape(target, resolved, t, duration, None)
    if overlay.getbbox():
        frame = Image.alpha_composite(frame.convert("RGBA"), overlay).convert("RGB")
    camera = scene["camera"]
    zoom = lerp(camera["zoom"][0], camera["zoom"][1], t / duration if duration else 0.0)
    pan = [lerp(camera["pan"][k], camera["pan"][k + 2], t / duration if duration else 0.0)
           for k in (0, 1)]
    if zoom > 1.0 or pan != [0.0, 0.0]:
        cw, ch = width / zoom, height / zoom
        cx = width / 2.0 + pan[0]
        cy = height / 2.0 + pan[1]
        left = max(0.0, min(width - cw, cx - cw / 2.0))
        top = max(0.0, min(height - ch, cy - ch / 2.0))
        frame = frame.crop((left, top, left + cw, top + ch)).resize(
            (width, height), Image.BICUBIC)
    return frame


def _draw_faded(draw: ImageDraw.ImageDraw, el: dict) -> None:
    """Draw a rect/ellipse/polygon/text element with an alpha-bearing fill."""
    a = int(max(0.0, min(1.0, el["alpha"])) * 255)
    fill = _hex_rgb(el["fill"]) + (a,)
    if el["type"] == "rect":
        x, y, w, h = el["x"], el["y"], el["w"], el["h"]
        draw.rectangle([x, y, x + w, y + h], fill=fill)
    elif el["type"] == "ellipse":
        x, y, w, h = el["x"], el["y"], el["w"], el["h"]
        draw.ellipse([x, y, x + w, y + h], fill=fill)
    elif el["type"] == "polygon":
        draw.polygon([(p[0], p[1]) for p in el["points"]], fill=fill)
    elif el["type"] == "text":
        font, _ = _load_font(el["size"], el.get("font", "regular") == "bold")
        draw.text((el["x"], el["y"]), el["text"], fill=fill,
                  font=font, anchor=el.get("anchor", "mm"))


def render_frames(plan: dict) -> Iterator[tuple[int, Image.Image]]:
    """Yield (frame_index, frame) for every frame of a validated plan.

    Deterministic: same plan bytes always yield the same frames.
    """
    plan = validate_plan(plan)
    width, height, fps = plan["width"], plan["height"], plan["fps"]
    index = 0
    for scene in plan["scenes"]:
        gradient = None
        dots_tables: dict[int, list[dict]] = {}
        for i, el in enumerate(scene["elements"]):
            if el["type"] == "gradient":
                gradient = _gradient_image(width, height, el["top"], el["bottom"])
            elif el["type"] == "dots":
                dots_tables[i] = _dots_table(el)
        frames = int(round(scene["duration_s"] * fps))
        for f in range(frames):
            t = f / fps
            yield index, _scene_frame(plan, scene, t, gradient, dots_tables)
            index += 1


def _ffmpeg_version() -> str:
    exe = shutil.which("ffmpeg")
    if not exe:
        return ""
    proc = subprocess.run([exe, "-version"], capture_output=True, text=True)
    first = (proc.stdout or "").splitlines()
    return first[0] if first else ""


def encode_frames(frames: Iterator[tuple[int, Image.Image]], width: int, height: int,
                  fps: int, out_path: str) -> dict:
    """Encode yielded frames to mp4 with ffmpeg. Returns encode accounting."""
    exe = shutil.which("ffmpeg")
    if not exe:
        raise RenderError("ffmpeg not found on PATH; cannot encode")
    started = time.perf_counter()
    cmd = [exe, "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgb24",
           "-s:v", f"{width}x{height}", "-r", str(fps), "-i", "pipe:0",
           "-an", "-c:v", "libx264", "-pix_fmt", "yuv420p",
           "-crf", "18", "-preset", "veryfast", "-movflags", "+faststart", out_path]
    proc = subprocess.Popen(cmd, stdin=subprocess.PIPE,
                            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    count = 0
    try:
        assert proc.stdin is not None
        for _, frame in frames:
            proc.stdin.write(frame.tobytes())
            count += 1
        proc.stdin.close()
    except BrokenPipeError:
        # ffmpeg died early; wait for it, then report what it said.
        proc.wait()
        err = proc.stderr.read().decode() if proc.stderr else ""
        raise RenderError(f"ffmpeg pipe broke: {err[-400:]}")
    rc = proc.wait()
    err = proc.stderr.read().decode() if proc.stderr else ""
    if rc != 0:
        raise RenderError(f"ffmpeg exited {rc}: {err[-600:]}")
    return {
        "frames_encoded": count,
        "encode_seconds": round(time.perf_counter() - started, 3),
        "ffmpeg": _ffmpeg_version(),
    }


def render_plan(plan: dict, out_path: str) -> dict:
    """Render a shot plan to an mp4 file. Returns the render record.

    The record is the accounting: plan hash, frame count, render + encode
    wall time on this host, encoder, and output size. It is the proof the
    clip came from this plan on this machine.
    """
    plan = validate_plan(plan)
    started = time.perf_counter()
    frames_iter = render_frames(plan)
    # Materialize frames first so render time is measured separately from encode.
    rendered = list(frames_iter)
    render_seconds = time.perf_counter() - started
    enc = encode_frames(iter(rendered), plan["width"], plan["height"], plan["fps"], out_path)
    total = time.perf_counter() - started
    plan_hash = hashlib.sha256(
        json.dumps(plan, sort_keys=True).encode()).hexdigest()[:16]
    return {
        "title": plan["title"],
        "out": out_path,
        "width": plan["width"],
        "height": plan["height"],
        "fps": plan["fps"],
        "scenes": [s["name"] for s in plan["scenes"]],
        "duration_s": round(total_duration(plan), 3),
        "frames": len(rendered),
        "plan_sha16": plan_hash,
        "render_seconds": round(render_seconds, 3),
        "encode_seconds": enc["encode_seconds"],
        "total_seconds": round(total, 3),
        "frames_per_second": round(len(rendered) / render_seconds, 2) if render_seconds else 0.0,
        "ffmpeg": enc["ffmpeg"],
        "bytes": os.path.getsize(out_path),
    }


def status() -> dict:
    """Tool availability on this host: ffmpeg, Pillow, numpy, fonts."""
    import PIL

    import numpy

    font_found = ""
    for path in _FONT_CANDIDATES:
        if os.path.exists(path):
            font_found = path
            break
    return {
        "ffmpeg": shutil.which("ffmpeg") or "",
        "ffprobe": shutil.which("ffprobe") or "",
        "ffmpeg_version": _ffmpeg_version(),
        "pillow": PIL.__version__,
        "numpy": numpy.__version__,
        "font": font_found,
        "ok": bool(shutil.which("ffmpeg") and shutil.which("ffprobe") and font_found),
    }
