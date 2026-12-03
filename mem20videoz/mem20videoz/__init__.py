"""mem20videoz — deterministic native video for mem20.

Describe a shot plan (scenes, durations, shapes, motion); the Procedural
Shot Renderer turns it into frames on CPU and encodes with ffmpeg. No
generative model, no external provider, no API key.
"""

from __future__ import annotations

from .brief import BriefError, parse_brief
from .domain import PlanError, lerp, total_duration, validate_plan
from .render import render_plan
from .verify import VerifyError, contact_sheet, probe_clip, verify_plan

__version__ = "0.1.0"

__all__ = [
    "__version__",
    "BriefError",
    "PlanError",
    "VerifyError",
    "lerp",
    "parse_brief",
    "total_duration",
    "validate_plan",
    "render_plan",
    "probe_clip",
    "verify_plan",
    "contact_sheet",
]
