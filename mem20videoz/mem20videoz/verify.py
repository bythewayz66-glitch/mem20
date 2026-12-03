"""Timeline Render Verifier: does the rendered file match its plan?

Probes the clip with ffprobe (duration, dimensions, frame rate, codec) and
compares against the shot plan. Also builds a contact sheet of sampled
frames so a human can see whether the render looks like the plan intended.
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess

from PIL import Image, ImageDraw, ImageFont

from .domain import total_duration

__all__ = ["VerifyError", "contact_sheet", "probe_clip", "verify_plan"]


class VerifyError(RuntimeError):
    """The clip could not be probed; the message carries the cause."""


def probe_clip(path: str) -> dict:
    """ffprobe a clip: duration, dimensions, fps, codec, size."""
    exe = shutil.which("ffprobe")
    if not exe:
        raise VerifyError("ffprobe not found on PATH")
    if not os.path.exists(path):
        raise VerifyError(f"no such clip: {path}")
    proc = subprocess.run(
        [exe, "-v", "error", "-show_format", "-show_streams",
         "-of", "json", path],
        capture_output=True, text=True)
    if proc.returncode != 0:
        raise VerifyError(f"ffprobe failed on {path}: {proc.stderr.strip()[-300:]}")
    data = json.loads(proc.stdout)
    streams = [s for s in data.get("streams", []) if s.get("codec_type") == "video"]
    if not streams:
        raise VerifyError(f"{path}: no video stream")
    s = streams[0]
    num, _, den = s.get("r_frame_rate", "0/1").partition("/")
    fps = float(num) / float(den) if den and float(den) else 0.0
    return {
        "duration_s": float(data.get("format", {}).get("duration", 0.0)),
        "width": int(s.get("width", 0)),
        "height": int(s.get("height", 0)),
        "fps": fps,
        "codec": s.get("codec_name", ""),
        "bytes": os.path.getsize(path),
    }


def verify_plan(plan: dict, clip_path: str) -> dict:
    """Check a rendered clip against its shot plan.

    Duration within 0.15s, exact dimensions, fps within 0.5. Returns a
    report dict; ok is False when any check fails, with the reason named.
    """
    probe = probe_clip(clip_path)
    expected_s = round(total_duration(plan), 3)
    checks: dict[str, dict] = {
        "duration": {
            "expected": expected_s,
            "actual": round(probe["duration_s"], 3),
            "ok": abs(probe["duration_s"] - expected_s) <= 0.15,
        },
        "width": {
            "expected": plan["width"],
            "actual": probe["width"],
            "ok": probe["width"] == plan["width"],
        },
        "height": {
            "expected": plan["height"],
            "actual": probe["height"],
            "ok": probe["height"] == plan["height"],
        },
        "fps": {
            "expected": plan["fps"],
            "actual": round(probe["fps"], 2),
            "ok": abs(probe["fps"] - plan["fps"]) <= 0.5,
        },
    }
    errors = [
        f"{name}: expected {c['expected']}, got {c['actual']}"
        for name, c in checks.items() if not c["ok"]
    ]
    return {"ok": not errors, "clip": clip_path, "probe": probe,
            "checks": checks, "errors": errors}


def _grab_frame(clip_path: str, t: float, out_path: str) -> None:
    exe = shutil.which("ffmpeg")
    if not exe:
        raise VerifyError("ffmpeg not found on PATH")
    # Output seeking (-ss after -i): input seeking asks for a frame with
    # pts >= t, and near the end of a clip there is none, so the grab
    # fails. Output seeking decodes from the start and emits the frame
    # at or just before t, which always exists.
    proc = subprocess.run(
        [exe, "-y", "-v", "error", "-i", clip_path, "-ss", str(t),
         "-frames:v", "1", out_path],
        capture_output=True, text=True)
    if proc.returncode != 0:
        raise VerifyError(f"frame grab at {t}s failed: {proc.stderr.strip()[-300:]}")


def contact_sheet(clip_path: str, out_path: str, count: int = 5) -> dict:
    """Sample `count` frames evenly across the clip into a grid PNG."""
    probe = probe_clip(clip_path)
    duration = probe["duration_s"]
    if duration <= 0:
        raise VerifyError(f"{clip_path}: zero duration, no frames to sample")
    # Clamp to the last frame's timestamp: ffmpeg's -ss matches frame pts,
    # and a time past the final pts (duration - 1/fps) yields no frame.
    last_pts = max(0.0, duration - 1.0 / probe["fps"]) if probe["fps"] else duration
    times = [min((i + 0.5) * duration / count, last_pts) for i in range(count)]
    import tempfile

    thumbs = []
    with tempfile.TemporaryDirectory() as tmp:
        for i, t in enumerate(times):
            frame_path = os.path.join(tmp, f"f{i}.png")
            _grab_frame(clip_path, t, frame_path)
            thumbs.append((t, Image.open(frame_path).convert("RGB")))
    tw, th = 320, int(320 * probe["height"] / probe["width"])
    cols = min(count, 3)
    rows = (count + cols - 1) // cols
    label_h = 22
    sheet = Image.new("RGB", (cols * tw, rows * (th + label_h)), (12, 12, 12))
    draw = ImageDraw.Draw(sheet)
    try:
        font = ImageFont.truetype(
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 14)
    except OSError:
        font = ImageFont.load_default()
    for i, (t, img) in enumerate(thumbs):
        x = (i % cols) * tw
        y = (i // cols) * (th + label_h)
        sheet.paste(img.resize((tw, th), Image.BICUBIC), (x, y))
        draw.text((x + 6, y + th + 4), f"t={t:.1f}s", fill=(222, 214, 196), font=font)
    sheet.save(out_path, format="PNG")
    return {"sheet": out_path, "frames": count, "times": [round(t, 2) for t in times],
            "bytes": os.path.getsize(out_path)}
