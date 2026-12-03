"""Shot-plan domain (Shotplan Compiler): schema, validation, keyframe math.

A shot plan is plain JSON. It describes what to draw, where, and how it
moves — never footage. Validation is strict: every bad value is rejected
with a message naming the field, so a bad plan fails before any frame is
rendered instead of producing a wrong video.
"""

from __future__ import annotations

import re
from typing import Any

__all__ = [
    "ELEMENT_TYPES",
    "PALETTE",
    "PlanError",
    "lerp",
    "ramp",
    "resolve_element",
    "total_duration",
    "validate_plan",
]

# Z Corps palette: obsidian / bone / acid green. Green is reserved for the
# one true, load-bearing thing in a shot; the renderer does not enforce
# taste, but the palette is the default everywhere.
PALETTE = {"obsidian": "#0C0C0C", "bone": "#DED6C4", "acid": "#CCFF00"}

_COLOR_RE = re.compile(r"^#[0-9A-Fa-f]{6}$")
ELEMENT_TYPES = {"gradient", "rect", "ellipse", "polygon", "text", "dots"}

_MAX_DIM = 3840
_MAX_SCENE_S = 120.0


class PlanError(ValueError):
    """A shot plan fails validation; the message names the bad field."""


def lerp(a: float, b: float, u: float) -> float:
    """Linear interpolation with u clamped to [0, 1]."""
    u = 0.0 if u < 0.0 else 1.0 if u > 1.0 else u
    return a + (b - a) * u


def ramp(t: float, t0: float, t1: float) -> float:
    """0 before t0, 1 after t1, linear between. t1 must be after t0."""
    if t <= t0:
        return 0.0
    if t >= t1:
        return 1.0
    return (t - t0) / (t1 - t0)


def _is_num(v: Any) -> bool:
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def _color(v: Any, where: str) -> str:
    if not isinstance(v, str) or not _COLOR_RE.match(v):
        raise PlanError(f"{where}: color must be #RRGGBB, got {v!r}")
    return v.upper()


def _num(v: Any, where: str) -> float:
    if not _is_num(v):
        raise PlanError(f"{where}: must be a number, got {v!r}")
    return float(v)


def _pair(v: Any, where: str) -> list:
    if not isinstance(v, (list, tuple)) or len(v) != 2:
        raise PlanError(f"{where}: must be a [a, b] pair, got {v!r}")
    return [_num(v[0], where), _num(v[1], where)]


def _quad(v: Any, where: str) -> list:
    if not isinstance(v, (list, tuple)) or len(v) != 4:
        raise PlanError(f"{where}: must be a [a, b, c, d] list, got {v!r}")
    return [_num(x, where) for x in v]


def _validate_motion(motion: Any, where: str) -> dict:
    if not isinstance(motion, dict):
        raise PlanError(f"{where}: motion must be an object, got {motion!r}")
    out: dict[str, Any] = {}
    for key in ("x", "y", "alpha"):
        if key in motion:
            out[key] = _pair(motion[key], f"{where}.motion.{key}")
    if "alpha" in out and not (0.0 <= out["alpha"][0] <= 1.0 and 0.0 <= out["alpha"][1] <= 1.0):
        raise PlanError(f"{where}.motion.alpha: values must be in [0, 1]")
    unknown = sorted(set(motion) - {"x", "y", "alpha"})
    if unknown:
        raise PlanError(f"{where}.motion: unknown keys {unknown}")
    return out


def _validate_fade(fade: Any, where: str, duration: float) -> list:
    pair = _pair(fade, where)
    if not (0.0 <= pair[0] < pair[1] <= duration):
        raise PlanError(
            f"{where}: fade window must satisfy 0 <= t0 < t1 <= {duration}, got {pair}"
        )
    return pair


def _validate_element(el: Any, where: str, duration: float) -> dict:
    if not isinstance(el, dict):
        raise PlanError(f"{where}: element must be an object, got {el!r}")
    etype = el.get("type")
    if etype not in ELEMENT_TYPES:
        raise PlanError(f"{where}.type: unknown element type {etype!r}")
    out: dict[str, Any] = {"type": etype}
    if etype == "gradient":
        if "motion" in el or "fade" in el or "fade_out" in el:
            raise PlanError(f"{where}: gradient does not take motion or fades")
        out["top"] = _color(el.get("top"), f"{where}.top")
        out["bottom"] = _color(el.get("bottom"), f"{where}.bottom")
    elif etype in ("rect", "ellipse"):
        out["x"] = _num(el.get("x"), f"{where}.x")
        out["y"] = _num(el.get("y"), f"{where}.y")
        out["w"] = _num(el.get("w"), f"{where}.w")
        out["h"] = _num(el.get("h"), f"{where}.h")
        if out["w"] <= 0 or out["h"] <= 0:
            raise PlanError(f"{where}: w and h must be > 0")
        out["fill"] = _color(el.get("fill"), f"{where}.fill")
        if "outline" in el:
            out["outline"] = _color(el.get("outline"), f"{where}.outline")
            out["outline_width"] = int(_num(el.get("outline_width", 1), f"{where}.outline_width"))
    elif etype == "polygon":
        pts = el.get("points")
        if not isinstance(pts, list) or len(pts) < 3:
            raise PlanError(f"{where}.points: polygon needs at least 3 points")
        out["points"] = [
            [_num(p[0], f"{where}.points"), _num(p[1], f"{where}.points")]
            for p in pts
        ]
        out["fill"] = _color(el.get("fill"), f"{where}.fill")
    elif etype == "text":
        text = el.get("text")
        if not isinstance(text, str) or not text:
            raise PlanError(f"{where}.text: must be a non-empty string")
        out["text"] = text
        out["x"] = _num(el.get("x"), f"{where}.x")
        out["y"] = _num(el.get("y"), f"{where}.y")
        size = el.get("size")
        if not isinstance(size, int) or isinstance(size, bool) or not (8 <= size <= 400):
            raise PlanError(f"{where}.size: must be an int in [8, 400], got {size!r}")
        out["size"] = size
        out["fill"] = _color(el.get("fill"), f"{where}.fill")
        font = el.get("font", "regular")
        if font not in ("regular", "bold"):
            raise PlanError(f"{where}.font: must be 'regular' or 'bold', got {font!r}")
        out["font"] = font
        out["anchor"] = el.get("anchor", "mm")
    elif etype == "dots":
        count = el.get("count")
        if not isinstance(count, int) or isinstance(count, bool) or not (1 <= count <= 500):
            raise PlanError(f"{where}.count: must be an int in [1, 500], got {count!r}")
        out["count"] = count
        out["fill"] = _color(el.get("fill"), f"{where}.fill")
        area = el.get("area")
        if not isinstance(area, (list, tuple)) or len(area) != 4:
            raise PlanError(f"{where}.area: must be [x, y, w, h], got {area!r}")
        out["area"] = [_num(x, f"{where}.area") for x in area]
        if out["area"][2] <= 0 or out["area"][3] <= 0:
            raise PlanError(f"{where}.area: w and h must be > 0")
        size = el.get("size", [1, 3])
        out["size"] = _pair(size, f"{where}.size")
        if not (1 <= out["size"][0] <= out["size"][1] <= 40):
            raise PlanError(f"{where}.size: must satisfy 1 <= min <= max <= 40")
        drift = el.get("drift", [0, 0])
        out["drift"] = _pair(drift, f"{where}.drift")
        seed = el.get("seed", 0)
        if not isinstance(seed, int) or isinstance(seed, bool):
            raise PlanError(f"{where}.seed: must be an int, got {seed!r}")
        out["seed"] = seed
        if "alpha" in el:
            out["alpha"] = _pair(el["alpha"], f"{where}.alpha")
            if not (0.0 <= out["alpha"][0] <= 1.0 and 0.0 <= out["alpha"][1] <= 1.0):
                raise PlanError(f"{where}.alpha: values must be in [0, 1]")
    if "motion" in el:
        out["motion"] = _validate_motion(el["motion"], where)
    if "fade" in el:
        out["fade"] = _validate_fade(el["fade"], f"{where}.fade", duration)
    if "fade_out" in el:
        out["fade_out"] = _validate_fade(el["fade_out"], f"{where}.fade_out", duration)
    return out


def _validate_scene(scene: Any, where: str) -> dict:
    if not isinstance(scene, dict):
        raise PlanError(f"{where}: scene must be an object, got {scene!r}")
    name = scene.get("name")
    if not isinstance(name, str) or not name:
        raise PlanError(f"{where}.name: must be a non-empty string")
    duration = _num(scene.get("duration_s"), f"{where}.duration_s")
    if not (0.0 < duration <= _MAX_SCENE_S):
        raise PlanError(f"{where}.duration_s: must be in (0, {_MAX_SCENE_S}], got {duration}")
    out: dict[str, Any] = {
        "name": name,
        "duration_s": duration,
        "background": _color(scene.get("background"), f"{where}.background"),
    }
    camera = scene.get("camera", {})
    if not isinstance(camera, dict):
        raise PlanError(f"{where}.camera: must be an object")
    zoom = _pair(camera.get("zoom", [1.0, 1.0]), f"{where}.camera.zoom")
    if zoom[0] < 1.0 or zoom[1] < 1.0:
        raise PlanError(f"{where}.camera.zoom: values must be >= 1.0 (zoom-out needs padding)")
    pan = _quad(camera.get("pan", [0, 0, 0, 0]), f"{where}.camera.pan")
    out["camera"] = {"zoom": zoom, "pan": pan}
    elements = scene.get("elements", [])
    if not isinstance(elements, list):
        raise PlanError(f"{where}.elements: must be a list")
    out["elements"] = [
        _validate_element(el, f"{where}.elements[{i}]", duration)
        for i, el in enumerate(elements)
    ]
    return out


def validate_plan(plan: Any) -> dict:
    """Validate a shot-plan dict and return a normalized copy.

    Raises PlanError naming the bad field. Normalization uppercases colors
    and fills in defaults (camera, font, anchor, drift, seed) so the
    renderer works off one canonical shape.
    """
    if not isinstance(plan, dict):
        raise PlanError(f"plan: must be an object, got {type(plan).__name__}")
    title = plan.get("title")
    if not isinstance(title, str) or not title:
        raise PlanError("plan.title: must be a non-empty string")
    width = plan.get("width")
    height = plan.get("height")
    fps = plan.get("fps")
    if not isinstance(width, int) or isinstance(width, bool) or not (64 <= width <= _MAX_DIM):
        raise PlanError(f"plan.width: must be an int in [64, {_MAX_DIM}], got {width!r}")
    if not isinstance(height, int) or isinstance(height, bool) or not (64 <= height <= _MAX_DIM):
        raise PlanError(f"plan.height: must be an int in [64, {_MAX_DIM}], got {height!r}")
    if not isinstance(fps, int) or isinstance(fps, bool) or not (1 <= fps <= 60):
        raise PlanError(f"plan.fps: must be an int in [1, 60], got {fps!r}")
    scenes = plan.get("scenes")
    if not isinstance(scenes, list) or not scenes:
        raise PlanError("plan.scenes: must be a non-empty list")
    return {
        "title": title,
        "width": width,
        "height": height,
        "fps": fps,
        "scenes": [_validate_scene(s, f"plan.scenes[{i}]") for i, s in enumerate(scenes)],
    }


def total_duration(plan: dict) -> float:
    """Total seconds across all scenes of a validated plan."""
    return sum(s["duration_s"] for s in plan["scenes"])


def resolve_element(el: dict, t: float, duration: float) -> dict:
    """Resolve one element's animated values at time t (seconds into scene).

    Applies full-duration motion ramps (x/y/alpha) and fade windows.
    Returns a copy with concrete x, y, alpha keys; untouched fields pass
    through unchanged.
    """
    out = dict(el)
    u = 0.0 if duration <= 0 else max(0.0, min(1.0, t / duration))
    motion = el.get("motion", {})
    for key in ("x", "y"):
        if key in motion:
            out[key] = lerp(motion[key][0], motion[key][1], u)
    alpha = 1.0
    if "alpha" in motion:
        alpha = lerp(motion["alpha"][0], motion["alpha"][1], u)
    if "fade" in el:
        alpha *= ramp(t, el["fade"][0], el["fade"][1])
    if "fade_out" in el:
        alpha *= 1.0 - ramp(t, el["fade_out"][0], el["fade_out"][1])
    out["alpha"] = max(0.0, min(1.0, alpha))
    return out
