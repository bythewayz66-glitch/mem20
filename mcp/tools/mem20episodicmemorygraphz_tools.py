"""mem20episodicmemorygraphz MCP tools."""
from __future__ import annotations
import json,os,sys
from typing import Any,Dict
try: import mcp_types as mt; MCP_SDK_AVAILABLE=True
except ImportError: MCP_SDK_AVAILABLE=False; mt=None  # type: ignore
_REPO_ROOT=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
def _load():
    # The only copy of this subsystem lives under
    # candy/absorbed/mem20selfz__mem20episodicmemorygraphz/; there is no
    # top-level mem20episodicmemorygraphz directory in this checkout, so
    # resolve it through the absorbed-package finder, the same helper
    # mcp/server.py uses at import time.
    if _REPO_ROOT not in sys.path: sys.path.insert(0,_REPO_ROOT)
    import mem20_absorbed
    mem20_absorbed.ensure_import_paths()
    import mem20episodicmemorygraphz.domain as domain  # type: ignore
    return domain
def _d(v): return json.dumps(v,indent=2,default=str)
class EpisodicMemoryGraphToolsMixin:
    def register_episodicmemorygraphz_tools(self):
        if not MCP_SDK_AVAILABLE: return
        self.tools["episodicmemorygraphz_status"]=mt.Tool(name="episodicmemorygraphz_status",title="Episodic Memory Graph Status",description="Report the episodic memory graph's real state: EpisodicService status on a temp DB plus the 6-peer ecosystem probe.",inputSchema={"type":"object","properties":{}})
        self.tools["episodicmemorygraphz_doctor"]=mt.Tool(name="episodicmemorygraphz_doctor",title="Episodic Memory Graph Doctor",description="Probe the episodic memory graph's 6 ecosystem peers.",inputSchema={"type":"object","properties":{}})
    async def _episodicmemorygraphz_status(self,args:Dict[str,Any])->str:
        try: return _d(_load().episodic_report())
        except Exception as e: return _d({"ok":False,"error":str(e)})
    async def _episodicmemorygraphz_doctor(self,args:Dict[str,Any])->str:
        try: return _d(_load().probe())
        except Exception as e: return _d({"ok":False,"error":str(e)})
