"""AGS pipelinez MCP tools."""
from __future__ import annotations
import json,os,sys
from typing import Any,Dict
try: import mcp_types as mt; MCP_SDK_AVAILABLE=True
except ImportError: MCP_SDK_AVAILABLE=False; mt=None  # type: ignore
def _load():
    # AGS pipelinez lives in mem20muse (fleetz), not this repo.
    import mem20muse.ags.pipelinez.domain as domain  # type: ignore
    return domain
def _d(v): return json.dumps(v,indent=2,default=str)
class PipelinezToolsMixin:
    def register_pipelinez_tools(self):
        if not MCP_SDK_AVAILABLE: return
        self.tools["pipelinez_status"]=mt.Tool(name="pipelinez_status",title="AGS pipelinez Status",description="Report with 6 peer judgements.",inputSchema={"type":"object","properties":{}})
        self.tools["pipelinez_doctor"]=mt.Tool(name="pipelinez_doctor",title="AGS pipelinez Doctor",description="Probe 6 peers.",inputSchema={"type":"object","properties":{}})
    async def _pipelinez_status(self,args:Dict[str,Any])->str:
        try: return _d(_load().pipeline_report())
        except Exception as e: return _d({"ok":False,"error":str(e)})
    async def _pipelinez_doctor(self,args:Dict[str,Any])->str:
        try: return _d(_load().probe())
        except Exception as e: return _d({"ok":False,"error":str(e)})
