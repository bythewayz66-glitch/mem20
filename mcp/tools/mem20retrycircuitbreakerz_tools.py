"""mem20retrycircuitbreakerz MCP tools.

Exposes the retry circuit breaker (``mem20retrycircuitbreakerz.breaker``)
as MCP tools so the Teamz runner and orchestrator can record stage
failures, ask whether a retry is allowed, inspect breaker state, and reset
a tripped breaker — all through the existing MCP surface.

Wiring (one line in ``mcp/server.py``, ``_MIXIN_SPECS``)::

    ["tools.mem20retrycircuitbreakerz_tools", "RetryCircuitBreakerzToolsMixin"],

plus the mixin name in the ``Mem20MCPServer`` base-class list in the same
file. The wiring is intentionally not applied in this change: shared
registry edits belong to the release that turns the tools on.
"""
from __future__ import annotations
import json,os,sys,threading
from typing import Any,Dict
try:
    import mcp_types as mt; MCP_SDK_AVAILABLE=True
except ImportError: MCP_SDK_AVAILABLE=False; mt=None  # type: ignore
_REPO_ROOT=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
def _load():
    project=os.path.join(_REPO_ROOT,"mem20retrycircuitbreakerz")
    if project not in sys.path: sys.path.insert(0,project)
    import mem20retrycircuitbreakerz.breaker as breaker  # type: ignore
    return breaker
def _d(v): return json.dumps(v,indent=2,default=str)
_breaker=None
_breaker_lock=threading.Lock()
def _get_breaker():
    global _breaker
    if _breaker is None:
        with _breaker_lock:
            if _breaker is None:
                _breaker=_load().RetryCircuitBreaker()
    return _breaker
def _require(args,key):
    v=args.get(key)
    if not isinstance(v,str) or not v.strip():
        raise ValueError(f"{key} must be a non-empty string")
    return v
class RetryCircuitBreakerzToolsMixin:
    def register_retrycircuitbreakerz_tools(self):
        if not MCP_SDK_AVAILABLE: return
        self.tools["retrycircuitbreakerz_record_failure"]=mt.Tool(name="retrycircuitbreakerz_record_failure",title="Record Stage Failure",description="Record one failure of a job stage. After 3 failures in 10 minutes (configurable) for the same (job, stage) the breaker trips: an intervention-required event is emitted and retries halt until reset.",inputSchema={"type":"object","properties":{"job":{"type":"string"},"stage":{"type":"string"},"error":{"type":"string"}},"required":["job","stage"]})
        self.tools["retrycircuitbreakerz_record_success"]=mt.Tool(name="retrycircuitbreakerz_record_success",title="Record Stage Success",description="Record one success of a job stage. Clears the failure window for that (job, stage); never closes an open breaker.",inputSchema={"type":"object","properties":{"job":{"type":"string"},"stage":{"type":"string"}},"required":["job","stage"]})
        self.tools["retrycircuitbreakerz_should_retry"]=mt.Tool(name="retrycircuitbreakerz_should_retry",title="Should Retry Stage",description="Ask whether a retry of a job stage is allowed right now. False when its breaker is open (tripped).",inputSchema={"type":"object","properties":{"job":{"type":"string"},"stage":{"type":"string"}},"required":["job","stage"]})
        self.tools["retrycircuitbreakerz_state"]=mt.Tool(name="retrycircuitbreakerz_state",title="Breaker State",description="Show the breaker state for one (job, stage): open/closed, failures in window, trip count.",inputSchema={"type":"object","properties":{"job":{"type":"string"},"stage":{"type":"string"}},"required":["job","stage"]})
        self.tools["retrycircuitbreakerz_reset"]=mt.Tool(name="retrycircuitbreakerz_reset",title="Reset Breaker",description="Manually reset (close) an open breaker for one (job, stage) after human inspection. Emits a breaker-reset event.",inputSchema={"type":"object","properties":{"job":{"type":"string"},"stage":{"type":"string"},"reason":{"type":"string"}},"required":["job","stage"]})
        self.tools["retrycircuitbreakerz_status"]=mt.Tool(name="retrycircuitbreakerz_status",title="Breaker Status",description="Estate-wide breaker summary: thresholds, tracked keys, open breakers.",inputSchema={"type":"object","properties":{}})
    async def _retrycircuitbreakerz_record_failure(self,args:Dict[str,Any])->str:
        try: return _d(_get_breaker().record_failure(_require(args,"job"),_require(args,"stage"),error=str(args.get("error",""))))
        except Exception as e: return _d({"ok":False,"error":f"{type(e).__name__}: {e}"})
    async def _retrycircuitbreakerz_record_success(self,args:Dict[str,Any])->str:
        try: return _d(_get_breaker().record_success(_require(args,"job"),_require(args,"stage")))
        except Exception as e: return _d({"ok":False,"error":f"{type(e).__name__}: {e}"})
    async def _retrycircuitbreakerz_should_retry(self,args:Dict[str,Any])->str:
        try:
            allowed=_get_breaker().should_retry(_require(args,"job"),_require(args,"stage"))
            return _d({"job":args["job"],"stage":args["stage"],"should_retry":allowed})
        except Exception as e: return _d({"ok":False,"error":f"{type(e).__name__}: {e}"})
    async def _retrycircuitbreakerz_state(self,args:Dict[str,Any])->str:
        try: return _d(_get_breaker().state(_require(args,"job"),_require(args,"stage")))
        except Exception as e: return _d({"ok":False,"error":f"{type(e).__name__}: {e}"})
    async def _retrycircuitbreakerz_reset(self,args:Dict[str,Any])->str:
        try: return _d(_get_breaker().reset(_require(args,"job"),_require(args,"stage"),reason=str(args.get("reason",""))))
        except Exception as e: return _d({"ok":False,"error":f"{type(e).__name__}: {e}"})
    async def _retrycircuitbreakerz_status(self,args:Dict[str,Any])->str:
        try: return _d(_get_breaker().status())
        except Exception as e: return _d({"ok":False,"error":f"{type(e).__name__}: {e}"})
def register(server):
    """Register the retry-circuit-breaker tools on an MCP server instance.

    Convenience wrapper around the mixin method; the server object needs a
    ``tools`` dict, exactly what ``Mem20MCPServer`` provides.
    """
    RetryCircuitBreakerzToolsMixin.register_retrycircuitbreakerz_tools(server)
