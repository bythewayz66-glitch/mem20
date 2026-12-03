"""Tests for the narrow brief parser (Prompt-to-Edit Compiler)."""

import pytest

from mem20videoz.brief import BriefError, parse_brief

_BRIEF = """title: Test brief
width: 320
height: 180
fps: 12
scene: opening
duration: 2
background: #0C0C0C
element: gradient top=#0C0C0C bottom=#2A1E12
element: text text="HELLO" x=160 y=90 size=32 fill=#DED6C4 font=bold fade=[0.5, 1.5]
element: rect x=10 y=10 w=50 h=20 fill=#CCFF00 mx0=10 mx1=100
"""


def test_parse_brief():
    plan = parse_brief(_BRIEF)
    assert plan["title"] == "Test brief"
    assert (plan["width"], plan["height"], plan["fps"]) == (320, 180, 12)
    assert len(plan["scenes"]) == 1
    scene = plan["scenes"][0]
    assert scene["name"] == "opening"
    assert scene["duration_s"] == 2
    assert len(scene["elements"]) == 3
    text = scene["elements"][1]
    assert text["type"] == "text" and text["text"] == "HELLO"
    assert text["fade"] == [0.5, 1.5]
    rect = scene["elements"][2]
    assert rect["motion"] == {"x": [10, 100]}


def test_unknown_key_names_line():
    with pytest.raises(BriefError, match="line 2"):
        parse_brief("title: x\nnope: 1\n")


def test_bad_number_names_line():
    with pytest.raises(BriefError, match="line 3"):
        parse_brief("title: x\nwidth: 320\nheight: tall\n")


def test_scene_key_before_scene():
    with pytest.raises(BriefError, match="line 1"):
        parse_brief("duration: 2\n")


def test_no_scenes_is_an_error():
    with pytest.raises(BriefError):
        parse_brief("title: Empty\n")


def test_comments_and_blanks_ignored():
    plan = parse_brief("# a comment\n\ntitle: C\nscene: s\nduration: 1\n")
    assert plan["title"] == "C"
    assert plan["scenes"][0]["name"] == "s"
