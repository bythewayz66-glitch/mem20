import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MCP = os.path.join(REPO, "mcp")
if MCP not in sys.path:
    sys.path.insert(0, MCP)

import server
import health


def _handler_name(tool_name):
    return "_" + tool_name.replace("-", "_")


def test_tool_count_matches_handlers():
    s = server.Mem20MCPServer()
    missing = [n for n in s.tools if not hasattr(s, _handler_name(n))]
    assert len(s.tools) > 0, "expected at least one tool"
    assert not missing, f"tools without handler: {missing}"


def test_unknown_tool_returns_error_result():
    import asyncio

    s = server.Mem20MCPServer()
    params = type("P", (), {"name": "nope", "arguments": {}})()

    async def go():
        return await s._handle_call_tool(None, params)

    res = asyncio.new_event_loop().run_until_complete(go())
    assert res.is_error is True
    assert "Unknown tool" in res.content[0].text


def test_metrics_exposes_instrumentation():
    s = server.Mem20MCPServer()
    m = s.metrics()
    for key in ("event_taxonomy", "tool_calls", "tool_errors", "tool_calls_total", "tool_errors_total"):
        assert key in m, f"missing metric {key}"
    assert m["event_taxonomy"] == ["tool.call", "tool.success", "tool.error"]


def test_health_endpoint_serves_metrics():
    import json
    import urllib.request

    s = server.Mem20MCPServer()
    httpd = health.start_health_server(s, 8094)
    try:
        assert httpd is not None, "health server failed to bind"
        data = json.loads(urllib.request.urlopen("http://127.0.0.1:8094/metrics", timeout=2).read())
        assert data["tools_registered"] == len(s.tools)
        assert data["service"] == "mem20-mcp"
    finally:
        if httpd is not None:
            httpd.shutdown()


def _call(s, name, arguments):
    import asyncio

    params = type("P", (), {"name": name, "arguments": arguments})()
    return asyncio.new_event_loop().run_until_complete(s._handle_call_tool(None, params))


def test_memory_tool_failure_is_mcp_error():
    """#477: plain-text memory failures must carry is_error=True."""
    s = server.Mem20MCPServer()
    # Missing epistemic_status: handler returns "Error: ..." prose, no store write.
    res = _call(s, "memory_store", {"content": "x"})
    assert res.is_error is True
    assert res.content[0].text.startswith("Error:")
    res = _call(s, "memory_recall_semantic", {})
    assert res.is_error is True
    assert "query is required" in res.content[0].text


def test_memory_error_classifier_shapes():
    f = server._is_memory_error_result
    for text in (
        "Error storing memory: boom",
        "Error: query is required",
        "Access denied: namespace does not exist",
        "No memories found for query: 'x'",
        "No self-model found for identity 'a'.",
        "VETO / BLOCKED: simulated",
    ):
        assert f("memory_store", text) is True, text
        assert f("self_model_get", text) is True, text
    for text in (
        "Stored in mem20 memory: [general] hi",
        "Memory recall results for 'x':\n\nError handling notes...",
        "**Self-Model — a**",
        "✅ Stored in shared namespace: ns",
        "No contradictions found for topic: x",
    ):
        assert f("memory_recall", text) is False, text
    # Non-memory tools are untouched: their success text may start with Error.
    assert f("some_other_tool", "Error: not a memory failure") is False
    assert f("memory_store", None) is False


def test_memory_tool_success_stays_not_error():
    s = server.Mem20MCPServer()

    async def fake_execute(tool_name, arguments):
        return "Stored in mem20 memory: [general] hi (tags: )"

    s._execute_tool = fake_execute
    res = _call(s, "memory_store", {"content": "hi", "epistemic_status": "observed"})
    assert res.is_error is False
    assert res.content[0].text.startswith("Stored in mem20 memory:")

    async def fake_denied(tool_name, arguments):
        return "Access denied: namespace does not exist"

    s._execute_tool = fake_denied
    res = _call(s, "memory_shared_recall", {"namespace": "nope", "query": "x"})
    assert res.is_error is True
    assert res.content[0].text.startswith("Access denied")
