"""mem20skillmemorytransferz MCP tools."""
from __future__ import annotations
import json,os,sys
from typing import Any,Dict
try: import mcp_types as mt; MCP_SDK_AVAILABLE=True
except ImportError: MCP_SDK_AVAILABLE=False; mt=None  # type: ignore
_REPO_ROOT=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
def _load():
    # The only copy of this subsystem lives under
    # candy/absorbed/fleetz-fabricz__mem20skillmemorytransferz/; there is no
    # top-level mem20skillmemorytransferz directory in this checkout, so the
    # old _load() (which inserted that nonexistent dir) always failed with
    # ModuleNotFoundError. Resolve it through the absorbed-package finder,
    # the same helper mcp/server.py uses at import time.
    if _REPO_ROOT not in sys.path: sys.path.insert(0,_REPO_ROOT)
    import mem20_absorbed
    mem20_absorbed.ensure_import_paths()
    import mem20skillmemorytransferz.domain as domain  # type: ignore
    return domain
def _skills():
    # The domain wrappers are thin pass-throughs to memory_engine.skills, so
    # the functional tools import the engine directly (the _substrate()
    # pattern in mcp/tools/memory_engine_tools.py) instead of going through
    # the absorbed domain.
    if _REPO_ROOT not in sys.path: sys.path.insert(0,_REPO_ROOT)
    from memory_engine import skills  # type: ignore
    return skills
def _d(v): return json.dumps(v,indent=2,default=str)
class SkillMemoryTransferToolsMixin:
    def register_skillmemorytransferz_tools(self):
        if not MCP_SDK_AVAILABLE: return
        self.tools["skillmemorytransferz_status"]=mt.Tool(name="skillmemorytransferz_status",title="Skill Memory Transfer Status",description="Report with 6 peer judgements.",inputSchema={"type":"object","properties":{}})
        self.tools["skillmemorytransferz_doctor"]=mt.Tool(name="skillmemorytransferz_doctor",title="Skill Memory Transfer Doctor",description="Probe 6 peers.",inputSchema={"type":"object","properties":{}})
        self.tools["skillmemorytransferz_export"]=mt.Tool(name="skillmemorytransferz_export",title="Skill Memory Transfer Export",description="Export a procedural skill by name, from the procedural store or, failing that, from the newest matching grounded ledger fact. Read-only.",inputSchema={"type":"object","properties":{"name":{"type":"string"},"actor":{"type":"string","default":"agent"}},"required":["name"]})
        self.tools["skillmemorytransferz_import"]=mt.Tool(name="skillmemorytransferz_import",title="Skill Memory Transfer Import",description="WRITE: import a skill dict into the shared procedural store and, by default, append it as a grounded ledger fact under topic skill:<name> labelled \"observed\". Importing a skill with an existing name silently overwrites it with no warning and no versioning. The procedural copy keeps the skill's preconditions, effects and category.",inputSchema={"type":"object","properties":{"skill":{"type":"object","properties":{"name":{"type":"string"},"description":{"type":"string"},"steps":{"type":"array","items":{"type":"string"}},"preconditions":{"type":"object"},"effects":{"type":"object"},"category":{"type":"string"}}},"persist":{"type":"boolean","default":True},"actor":{"type":"string","default":"agent"}},"required":["skill"]})
        self.tools["skillmemorytransferz_transfer"]=mt.Tool(name="skillmemorytransferz_transfer",title="Skill Memory Transfer Transfer",description="WRITE: export a skill by name and re-import it, copying it into the grounded ledger. Always persists; there is no persist=False path.",inputSchema={"type":"object","properties":{"name":{"type":"string"},"actor":{"type":"string","default":"agent"}},"required":["name"]})
        self.tools["skillmemorytransferz_list"]=mt.Tool(name="skillmemorytransferz_list",title="Skill Memory Transfer List",description="List transferred skills from grounded ledger facts under topic skill:. Read-only. A skill re-imported N times appears N times (one entry per ledger fact).",inputSchema={"type":"object","properties":{"k":{"type":"integer","default":50}}})
        self.tools["skillmemorytransferz_health"]=mt.Tool(name="skillmemorytransferz_health",title="Skill Memory Transfer Health",description="Report skill-transfer health: count of transferred ledger facts (with duplicates) and the procedural+ledger backend. Read-only.",inputSchema={"type":"object","properties":{}})
    async def _skillmemorytransferz_status(self,args:Dict[str,Any])->str:
        try: return _d(_load().transfer_report())
        except Exception as e: return _d({"ok":False,"error":str(e)})
    async def _skillmemorytransferz_doctor(self,args:Dict[str,Any])->str:
        try: return _d(_load().probe())
        except Exception as e: return _d({"ok":False,"error":str(e)})
    async def _skillmemorytransferz_export(self,args:Dict[str,Any])->str:
        return _d(_skills().export_skill(args.get("name") or "",actor=args.get("actor") or "agent"))
    async def _skillmemorytransferz_import(self,args:Dict[str,Any])->str:
        skill=args.get("skill")
        if not isinstance(skill,dict):
            return _d({"ok":False,"error":"skill needs name"})
        return _d(_skills().import_skill(skill,actor=args.get("actor") or "agent",persist=bool(args.get("persist",True))))
    async def _skillmemorytransferz_transfer(self,args:Dict[str,Any])->str:
        return _d(_skills().transfer_skill(args.get("name") or "",actor=args.get("actor") or "agent"))
    async def _skillmemorytransferz_list(self,args:Dict[str,Any])->str:
        try: k=int(args.get("k",50))
        except (TypeError,ValueError): return _d({"ok":False,"error":"k must be an integer"})
        return _d(_skills().list_transferred_skills(k=k))
    async def _skillmemorytransferz_health(self,args:Dict[str,Any])->str:
        return _d(_skills().skills_health())
