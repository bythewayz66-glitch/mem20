import os, sys
_root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
for _p in (_root, os.path.join(_root, "mem20core")):
    if _p not in sys.path: sys.path.insert(0, _p)
from mem20core.fixes import *  # noqa: F401,F403
from mem20core.fixes import patch as _patch
_patch(roadmap=os.path.join(os.path.dirname(__file__), "roadmap.json"))
from mem20core.fixes import load_roadmap  # noqa: F401,E402
