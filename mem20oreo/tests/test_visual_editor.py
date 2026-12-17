"""Visual editor tests: canvas renderer, node registry and interaction
handler operate on a real parsed GIR graph.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from mem20oreo.parser.gir import NodeKind
from mem20oreo.parser.nl_parser.semantic_parser import parse_nl
from mem20oreo.visual_editor import (
    create_canvas_renderer,
    create_interaction_handler,
    create_node,
    get_node_registry,
    get_palette_categories,
)

PROGRAM = "define function main() -> Int { return 42 }"


def test_canvas_renders_parsed_graph_with_layout():
    graph = parse_nl(PROGRAM)
    renderer = create_canvas_renderer(graph)
    commands = renderer.render()
    assert commands
    positions = {(n.metadata["x"], n.metadata["y"])
                 for n in graph.nodes.values()}
    assert len(positions) == len(graph.nodes), "nodes must not stack"
    state = json.loads(renderer.to_json())
    assert len(state["nodes"]) == len(graph.nodes)


def test_canvas_hit_test_finds_node_at_its_position():
    graph = parse_nl(PROGRAM)
    renderer = create_canvas_renderer(graph)
    node = next(iter(graph.nodes.values()))
    screen_x, screen_y = renderer.viewport.world_to_screen(
        node.metadata["x"] + 5, node.metadata["y"] + 5)
    hit = renderer.hit_test_node(screen_x, screen_y)
    assert hit == node.id


def test_node_registry_creates_every_palette_kind():
    registry = get_node_registry()
    assert registry.all_templates()
    for category in get_palette_categories():
        for entry in category["nodes"]:
            node = create_node(NodeKind(entry["kind"]))
            assert node.kind is NodeKind(entry["kind"])


def test_interaction_handler_constructs_over_graph():
    graph = parse_nl(PROGRAM)
    renderer = create_canvas_renderer(graph)
    handler = create_interaction_handler(graph, renderer)
    assert handler is not None
