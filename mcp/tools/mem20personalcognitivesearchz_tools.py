"""mem20personalcognitivesearchz MCP tools."""
from __future__ import annotations
import json,os,sys
from typing import Any,Dict
try: import mcp_types as mt; MCP_SDK_AVAILABLE=True
except ImportError: MCP_SDK_AVAILABLE=False; mt=None  # type: ignore
_REPO_ROOT=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
def _load():
    if _REPO_ROOT not in sys.path: sys.path.insert(0,_REPO_ROOT)
    import mem20_absorbed  # type: ignore
    mem20_absorbed.ensure_import_paths()
    import mem20personalcognitivesearchz.domain as domain  # type: ignore
    return domain
def _search():
    if _REPO_ROOT not in sys.path: sys.path.insert(0,_REPO_ROOT)
    from memory_engine import search  # type: ignore
    return search
def _d(v): return json.dumps(v,indent=2,default=str)
_MODES=("hybrid","semantic","keyword")
def _without_error_rows(rows):
    """Drop backend failure rows from a search result.

    The search backends return a fake one-row result instead of raising when
    their dependencies are missing (e.g. [{"error": "No search dependencies
    installed"}]); a row carrying an "error" key is never a hit. A dict result
    (an ok:false error dict) passes through untouched.
    """
    if isinstance(rows,dict): return rows
    return [r for r in rows if isinstance(r,dict) and "error" not in r]
class PersonalCognitiveSearchToolsMixin:
    def register_personalcognitivesearchz_tools(self):
        if not MCP_SDK_AVAILABLE: return
        self.tools["personalcognitivesearchz_status"]=mt.Tool(name="personalcognitivesearchz_status",title="Personal Cognitive Search Status",description="Report with 6 peer judgements.",inputSchema={"type":"object","properties":{}})
        self.tools["personalcognitivesearchz_doctor"]=mt.Tool(name="personalcognitivesearchz_doctor",title="Personal Cognitive Search Doctor",description="Probe 6 peers.",inputSchema={"type":"object","properties":{}})
        self.tools["personalcognitivesearchz_search"]=mt.Tool(name="personalcognitivesearchz_search",title="Personal Cognitive Search",description="Ranked search across grounded memory: hybrid (BM25 + vector RRF fusion) with a keyword fallback, results deduped and tagged with _source. One call instead of memory_recall_hybrid / memory_recall_semantic / memory_recall. Limits: keyword mode matches on the topic field only (substring on topic, not full-text over content), so a fact whose content matches but whose topic does not is invisible to it; include_simulated only affects the keyword path and is ignored by hybrid/semantic.",inputSchema={"type":"object","properties":{"query":{"type":"string","description":"Search query"},"k":{"type":"integer","default":10},"topic":{"type":"string","description":"Optional topic filter"},"include_simulated":{"type":"boolean","default":False,"description":"Also surface simulated records; keyword path only"},"mode":{"type":"string","enum":["hybrid","semantic","keyword"],"default":"hybrid","description":"Retrieval mode"}},"required":["query"]})
        self.tools["personalcognitivesearchz_health"]=mt.Tool(name="personalcognitivesearchz_health",title="Personal Cognitive Search Health",description="Report the search index health: which retrieval halves are installed and whether the vector/BM25/graph indexes agree with the ledger.",inputSchema={"type":"object","properties":{}})
    async def _personalcognitivesearchz_status(self,args:Dict[str,Any])->str:
        try: return _d(_load().cogsearch_report())
        except Exception as e: return _d({"ok":False,"error":str(e)})
    async def _personalcognitivesearchz_doctor(self,args:Dict[str,Any])->str:
        try: return _d(_load().probe())
        except Exception as e: return _d({"ok":False,"error":str(e)})
    async def _personalcognitivesearchz_search(self,args:Dict[str,Any])->str:
        mode=args.get("mode","hybrid")
        if mode not in _MODES:
            return _d({"ok":False,"error":f"unknown mode {mode!r}: expected one of {', '.join(_MODES)}"})
        rows=_search().cognitive_search(args.get("query",""),k=int(args.get("k",10)),topic=args.get("topic"),include_simulated=bool(args.get("include_simulated",False)),mode=mode)
        return _d(_without_error_rows(rows))
    async def _personalcognitivesearchz_health(self,args:Dict[str,Any])->str:
        return _d(_search().search_health())
