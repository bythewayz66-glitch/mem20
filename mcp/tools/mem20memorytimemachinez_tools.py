"""mem20memorytimemachinez MCP tools."""
from __future__ import annotations
import json,os,sys
from typing import Any,Dict
try: import mcp_types as mt; MCP_SDK_AVAILABLE=True
except ImportError: MCP_SDK_AVAILABLE=False; mt=None  # type: ignore
_REPO_ROOT=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
def _load():
    # The only copy of this subsystem lives under
    # candy/absorbed/mem20enginez__mem20memorytimemachinez/; there is no
    # top-level mem20memorytimemachinez directory in this checkout, so
    # resolve it through the absorbed-package finder, the same helper
    # mcp/server.py uses at import time.
    if _REPO_ROOT not in sys.path: sys.path.insert(0,_REPO_ROOT)
    import mem20_absorbed
    mem20_absorbed.ensure_import_paths()
    import mem20memorytimemachinez.domain as domain  # type: ignore
    return domain
def _temporal():
    # As-of recall lives in memory_engine.temporal (the ledger-backed
    # temporal helpers), not in the absorbed domain's pure state-dict
    # functions; import the engine directly, the _substrate() pattern in
    # mcp/tools/memory_engine_tools.py.
    if _REPO_ROOT not in sys.path: sys.path.insert(0,_REPO_ROOT)
    from memory_engine import temporal  # type: ignore
    return temporal
def _d(v): return json.dumps(v,indent=2,default=str)
class MemoryTimeMachineToolsMixin:
    def register_memorytimemachinez_tools(self):
        if not MCP_SDK_AVAILABLE: return
        self.tools["memorytimemachinez_status"]=mt.Tool(name="memorytimemachinez_status",title="Memory Time Machine Status",description="Report the memory time machine's real state: pure-function self-check plus memory_engine temporal health.",inputSchema={"type":"object","properties":{}})
        self.tools["memorytimemachinez_doctor"]=mt.Tool(name="memorytimemachinez_doctor",title="Memory Time Machine Doctor",description="Probe the memory time machine's snapshot/rewind/replay/diff self-check.",inputSchema={"type":"object","properties":{}})
        self.tools["memorytimemachinez_as_of"]=mt.Tool(name="memorytimemachinez_as_of",title="Memory Time Machine As Of",description="Recall grounded ledger state as of an ISO timestamp (omit when for now). Read-only; defaults to grounded-only.",inputSchema={"type":"object","properties":{"when":{"type":"string"},"topic":{"type":"string"},"tags":{"type":"array","items":{"type":"string"}},"k":{"type":"integer","default":20},"include_simulated":{"type":"boolean","default":False}}})
    async def _memorytimemachinez_status(self,args:Dict[str,Any])->str:
        try: return _d(_load().timemachine_report())
        except Exception as e: return _d({"ok":False,"error":str(e)})
    async def _memorytimemachinez_doctor(self,args:Dict[str,Any])->str:
        try: return _d(_load().probe())
        except Exception as e: return _d({"ok":False,"error":str(e)})
    async def _memorytimemachinez_as_of(self,args:Dict[str,Any])->str:
        try:
            when=args.get("when")
            if when is not None and not isinstance(when,str):
                return _d({"ok":False,"error":"when must be an ISO timestamp string"})
            topic=args.get("topic")
            if topic is not None and not isinstance(topic,str):
                return _d({"ok":False,"error":"topic must be a string"})
            tags=args.get("tags")
            if tags is not None and (not isinstance(tags,list) or not all(isinstance(t,str) for t in tags)):
                return _d({"ok":False,"error":"tags must be a list of strings"})
            try: k=int(args.get("k",20))
            except (TypeError,ValueError): return _d({"ok":False,"error":"k must be an integer"})
            facts=_temporal().as_of(when,topic=topic,tags=tags,k=k,include_simulated=bool(args.get("include_simulated",False)))
            return _d({"ok":True,"as_of":when or "now","count":len(facts),"facts":facts})
        except Exception as e: return _d({"ok":False,"error":str(e)})
