"""DSL reachability of the whole dispatched op surface (S3, dsl-verb-parity).

An op advertised in `rpc.hpp`, listed by `initialize` and documented in
`docs/RPC.md` is not actually reachable by an agent if it has no verb in the
DSL: the four entry points are supposed to share one dispatcher, so an op
callable only over JSON-RPC is a hole in the "one dispatcher" rule. These
tests drive the generic passthrough through `kiln.command()`, which is the
same path a typed or generated DSL line takes.

The `command` reply is `{'ok', 'message', 'data'}`, so the assertions are on
`ok` and on the message, which reports the values the op actually received —
that is what proves `fps=24` arrived as a number and not the string "24".
"""

import pytest


def dsl(kiln, line):
    """Run one DSL line and return the reply dict."""
    return kiln.command(line)


def test_clip_verbs_reach_the_dispatcher(kiln):
    """clip_create carries the positional subject as `name`, not `target`."""
    r = dsl(kiln, "clip_create name=bob fps=24")
    assert r["ok"], r
    assert "'bob'" in r["message"]
    # fps was typed as a number: the op echoes it with float formatting.
    assert "24.000000 fps" in r["message"]

    r = dsl(kiln, "clip_list")
    assert r["ok"], r
    assert "bob" in r["message"]

    r = dsl(kiln, "clip_set name=bob")
    assert r["ok"], r
    assert "bob" in r["message"]


def test_numeric_kv_is_typed_not_stringified(kiln):
    """`fps=30` must arrive as a number. If the passthrough left it a string,
    require_f would reject the op — so a specific fps in the reply is proof."""
    r = dsl(kiln, "clip_create name=fast fps=30")
    assert r["ok"], r
    assert "30.000000 fps" in r["message"]


def test_key_reaches_the_dispatcher(kiln):
    """`key` takes the node as its positional subject."""
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    assert dsl(kiln, "clip_create name=bob fps=24")["ok"]
    r = dsl(kiln, "key Box frame=1 translation=0,0,0")
    assert r["ok"], r
    assert "Box" in r["message"]


def test_graph_verbs_use_graph_as_subject(kiln):
    """The graph_* family takes `graph`, which is why one subject rule for all
    families was wrong: with `name` every graph_* call failed with
    "no graph named ''"."""
    r = dsl(kiln, "graph_create name=g1")
    assert r["ok"], r

    r = dsl(kiln, "graph_types")
    assert r["ok"], r

    r = dsl(kiln, "graph_node g1 type=primitive name=cube")
    assert r["ok"], r

    r = dsl(kiln, "graph_info g1")
    assert r["ok"], r


def test_raw_json_argument_object(kiln):
    """`<op> {json}` is the escape hatch for arguments that do not fit k=v."""
    r = dsl(kiln, 'clip_create {"name":"raw","fps":12}')
    assert r["ok"], r
    assert "12.000000 fps" in r["message"]


def test_remesh_reaches_the_dispatcher(kiln):
    """A geometry op from the advisory set, end to end on a real mesh."""
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    r = dsl(kiln, "remesh resolution=16")
    assert r["ok"], r
    assert "remeshed" in r["message"]
