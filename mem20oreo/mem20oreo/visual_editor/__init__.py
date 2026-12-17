"""OREO Visual Editor package.

Computational editors (canvas/, nodes/, interaction/) render the GIR for
program-level code. The architecture web editor (parser/architecture/visual.py)
provides the NL + visual talk/draw interface for modeling application
architecture; it is exposed here via .architecture.
"""

from .canvas.renderer import CanvasRenderer, Viewport, create_canvas_renderer
from .interaction.tools import InteractionHandler, create_interaction_handler
from .nodes.node_registry import (
    NodeRegistry,
    create_node,
    get_node_registry,
    get_palette_categories,
)

__all__ = [
    "CanvasRenderer",
    "Viewport",
    "create_canvas_renderer",
    "InteractionHandler",
    "create_interaction_handler",
    "NodeRegistry",
    "create_node",
    "get_node_registry",
    "get_palette_categories",
]
