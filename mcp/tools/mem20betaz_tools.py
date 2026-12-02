"""mem20betaz MCP tools."""
from __future__ import annotations
import json,os,sys
from typing import Any,Dict
try: import mcp_types as mt; MCP_SDK_AVAILABLE=True
except ImportError: MCP_SDK_AVAILABLE=False; mt=None  # type: ignore
_REPO_ROOT=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
def _load():
    p=os.path.join(_REPO_ROOT,"mem20betaz")
    if p not in sys.path: sys.path.insert(0,p)
    import mem20betaz.runtime as runtime  # type: ignore
    return runtime
def _d(v): return json.dumps(v,indent=2,default=str)
class BetazToolsMixin:
    def register_betaz_tools(self):
        if not MCP_SDK_AVAILABLE: return
        self.tools["betaz_status"]=mt.Tool(name="betaz_status",title="Betaz Status",description="Beta-test subsystem status: peer checks + stored finding counts.",inputSchema={"type":"object","properties":{}})
        self.tools["betaz_doctor"]=mt.Tool(name="betaz_doctor",title="Betaz Doctor",description="Probe betaz peers and report transport/account/signer availability.",inputSchema={"type":"object","properties":{}})
        self.tools["betaz_probe"]=mt.Tool(name="betaz_probe",title="Betaz Probe",description="Run live beta probes against production (a probe id, a surface, or all). Safe mutations only: betaz- test accounts and synthetic events; never real money.",inputSchema={"type":"object","properties":{"target":{"type":"string","description":"probe id, surface (shop/store/accounts/mcp/control/docs), or all"}},"required":["target"]})
        self.tools["betaz_report"]=mt.Tool(name="betaz_report",title="Betaz Report",description="Latest probe run with findings and failures.",inputSchema={"type":"object","properties":{"run_id":{"type":"integer","description":"run id, or omit for latest"}}})
    async def _betaz_status(self,args:Dict[str,Any])->str:
        try: return _d(_load().Service().status())
        except Exception as e: return _d({"ok":False,"error":str(e)})
    async def _betaz_doctor(self,args:Dict[str,Any])->str:
        try: return _d(_load().Service().doctor())
        except Exception as e: return _d({"ok":False,"error":str(e)})
    async def _betaz_probe(self,args:Dict[str,Any])->str:
        try: return _d(_load().Service().probe(str(args.get("target","all"))))
        except Exception as e: return _d({"ok":False,"error":str(e)})
    async def _betaz_report(self,args:Dict[str,Any])->str:
        try:
            run_id=args.get("run_id")
            return _d(_load().Service().report(int(run_id) if run_id is not None else None))
        except Exception as e: return _d({"ok":False,"error":str(e)})
