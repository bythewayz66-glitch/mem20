"""Prompt-to-Edit Compiler, smallest real version: a deterministic parser
for a narrow brief format.

A brief is line-based ``key: value`` text. It compiles to the same JSON shot
plan the renderer consumes, so the plan stays editable: compile the brief,
edit the JSON, then render. Anything the narrow format cannot express is
rejected with the line number instead of being guessed.
"""

from __future__ import annotations

import re

from .domain import validate_plan

__all__ = ["BriefError", "parse_brief"]

_PLAN_KEYS = {"title", "width", "height", "fps"}
_SCENE_KEYS = {"scene", "duration", "background", "camera_zoom", "camera_pan"}
_NUM_RE = re.compile(r"^-?\d+(\.\d+)?$")
_QUOTED_RE = re.compile(r'^"(.*)"$')


class BriefError(ValueError):
    """A brief fails to parse; the message carries the line number."""


def _parse_value(raw: str, lineno: int):
    raw = raw.strip()
    m = _QUOTED_RE.match(raw)
    if m:
        return m.group(1)
    if raw.startswith("[") and raw.endswith("]"):
        inner = raw[1:-1].strip()
        if not inner:
            return []
        parts = [p.strip() for p in inner.split(",")]
        out = []
        for p in parts:
            if not _NUM_RE.match(p):
                raise BriefError(f"line {lineno}: bad number {p!r} in list")
            out.append(float(p) if "." in p else int(p))
        return out
    if _NUM_RE.match(raw):
        return float(raw) if "." in raw else int(raw)
    if raw.startswith("#"):
        return raw
    return raw


def _parse_element_params(rest: str, lineno: int) -> dict:
    params: dict[str, object] = {}
    tokens: list[str] = []
    current: list[str] = []
    in_quotes = False
    depth = 0
    for ch in rest:
        if ch == '"':
            in_quotes = not in_quotes
            current.append(ch)
        elif ch == "[" and not in_quotes:
            depth += 1
            current.append(ch)
        elif ch == "]" and not in_quotes:
            depth -= 1
            current.append(ch)
        elif ch == " " and not in_quotes and depth == 0:
            if current:
                tokens.append("".join(current))
                current = []
        else:
            current.append(ch)
    if current:
        tokens.append("".join(current))
    if not tokens:
        raise BriefError(f"line {lineno}: element needs a type")
    params["type"] = tokens[0]
    for tok in tokens[1:]:
        if "=" not in tok:
            raise BriefError(f"line {lineno}: element param {tok!r} needs key=value")
        key, _, raw = tok.partition("=")
        if key in ("mx0", "mx1", "my0", "my1", "alpha0", "alpha1"):
            params.setdefault("motion", {})[key] = _parse_value(raw, lineno)
        elif key in ("fade", "fade_out"):
            params[key] = _parse_value(raw, lineno)
        elif key == "points":
            pts = []
            for pair in raw.split(";"):
                pair = pair.strip()
                if not pair:
                    continue
                xs, _, ys = pair.partition(",")
                if not _NUM_RE.match(xs.strip()) or not _NUM_RE.match(ys.strip()):
                    raise BriefError(f"line {lineno}: bad point {pair!r}")
                pts.append([float(xs) if "." in xs else int(xs),
                            float(ys) if "." in ys else int(ys)])
            params["points"] = pts
        else:
            params[key] = _parse_value(raw, lineno)
    motion = params.get("motion")
    if isinstance(motion, dict):
        merged: dict[str, list] = {}
        if "mx0" in motion or "mx1" in motion:
            merged["x"] = [motion.get("mx0", 0), motion.get("mx1", 0)]
        if "my0" in motion or "my1" in motion:
            merged["y"] = [motion.get("my0", 0), motion.get("my1", 0)]
        if "alpha0" in motion or "alpha1" in motion:
            merged["alpha"] = [motion.get("alpha0", 1), motion.get("alpha1", 1)]
        params["motion"] = merged
    return params


def parse_brief(text: str) -> dict:
    """Parse brief text into a validated shot-plan dict.

    Plan keys: title, width, height, fps. Scene keys: scene (starts a new
    scene), duration, background, camera_zoom, camera_pan. Element lines:
    ``element: <type> key=value ...``. Unknown keys and bad values raise
    BriefError with the line number.
    """
    plan: dict[str, object] = {"title": "", "width": 1280, "height": 720, "fps": 24,
                               "scenes": []}
    scene: dict[str, object] | None = None
    for lineno, raw_line in enumerate(text.splitlines(), start=1):
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        if ":" not in line:
            raise BriefError(f"line {lineno}: expected 'key: value', got {line!r}")
        key, _, value = line.partition(":")
        key = key.strip()
        value = value.strip()
        if key in _PLAN_KEYS:
            if scene is not None:
                raise BriefError(f"line {lineno}: plan key {key!r} must come before the first scene")
            parsed = _parse_value(value, lineno)
            if key in ("width", "height", "fps"):
                if not isinstance(parsed, int) or isinstance(parsed, bool):
                    raise BriefError(f"line {lineno}: {key} must be an integer, got {value!r}")
            plan[key] = parsed
        elif key in _SCENE_KEYS or key == "element":
            if key == "scene":
                if scene is not None:
                    plan["scenes"].append(scene)  # type: ignore[arg-type]
                scene = {"name": value, "duration_s": 0, "background": "#0C0C0C",
                         "elements": []}
            elif scene is None:
                raise BriefError(f"line {lineno}: scene key {key!r} before any 'scene:' line")
            elif key == "duration":
                parsed = _parse_value(value, lineno)
                if not isinstance(parsed, (int, float)) or isinstance(parsed, bool):
                    raise BriefError(f"line {lineno}: duration must be a number, got {value!r}")
                scene["duration_s"] = parsed
            elif key == "background":
                scene["background"] = _parse_value(value, lineno)
            elif key == "camera_zoom":
                scene.setdefault("camera", {})["zoom"] = _parse_value(value, lineno)
            elif key == "camera_pan":
                scene.setdefault("camera", {})["pan"] = _parse_value(value, lineno)
            elif key == "element":
                scene["elements"].append(_parse_element_params(value, lineno))  # type: ignore[union-attr]
        else:
            raise BriefError(f"line {lineno}: unknown key {key!r}")
    if scene is not None:
        plan["scenes"].append(scene)  # type: ignore[arg-type]
    try:
        return validate_plan(plan)
    except Exception as exc:
        raise BriefError(str(exc)) from exc
