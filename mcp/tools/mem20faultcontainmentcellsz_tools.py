"""mem20faultcontainmentcellsz MCP tools."""
from __future__ import annotations
import json,os,sys
from typing import Any,Dict
try: import mcp_types as mt; MCP_SDK_AVAILABLE=True
except ImportError: MCP_SDK_AVAILABLE=False; mt=None  # type: ignore
_REPO_ROOT=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
def _load():
    # The only copy of this subsystem lives under
    # candy/absorbed/mem20simz__mem20faultcontainmentcellsz/; there is no
    # top-level mem20faultcontainmentcellsz directory in this checkout, so
    # resolve it through the absorbed-package finder, the same helper
    # mcp/server.py uses at import time.
    if _REPO_ROOT not in sys.path: sys.path.insert(0,_REPO_ROOT)
    import mem20_absorbed
    mem20_absorbed.ensure_import_paths()
    import mem20faultcontainmentcellsz.domain as domain  # type: ignore
    return domain
def _d(v): return json.dumps(v,indent=2,default=str)
class FaultContainmentCellsToolsMixin:
    def register_faultcontainmentcellsz_tools(self):
        if not MCP_SDK_AVAILABLE: return
        self.tools["faultcontainmentcellsz_status"]=mt.Tool(name="faultcontainmentcellsz_status",title="Fault Containment Cells Status",description="Report the fault containment cells' real state: Engine simulator scenarios, metrics, and memory_engine containment health.",inputSchema={"type":"object","properties":{}})
        self.tools["faultcontainmentcellsz_doctor"]=mt.Tool(name="faultcontainmentcellsz_doctor",title="Fault Containment Cells Doctor",description="Probe the fault containment cells via the Engine simulator scenarios.",inputSchema={"type":"object","properties":{}})
    async def _faultcontainmentcellsz_status(self,args:Dict[str,Any])->str:
        try: return _d(_load().containment_report())
        except Exception as e: return _d({"ok":False,"error":str(e)})
    async def _faultcontainmentcellsz_doctor(self,args:Dict[str,Any])->str:
        try: return _d(_load().probe())
        except Exception as e: return _d({"ok":False,"error":str(e)})
