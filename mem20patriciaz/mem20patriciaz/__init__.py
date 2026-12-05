"""mem20patriciaz — Patricia / RCR: QA, repair, certification, and the sole
roadmap-registry authority for mem20.

Patricia is a dual agent: (a) QA/Repair/Certification — Gate A and Gate B,
repair-to-100% — and (b) the Roadmap Governance Operator, the only
authority allowed to mutate the ``roadmaps/`` registry. She never blocks
execution; she repairs the candidate until it satisfies every gate and
records what she changed. Passing Gate A never substitutes for Gate B.

This is a fresh mem20-native implementation from the governance rules in
Jesse's ChatGPT export (FreeStack, Jul–Aug 2026). No Patricia or Judy
source code exists in that export — only rules text — so nothing here was
harvested from code.
"""

from .gates import GateResult, gate_a, gate_b
from .registry import OPERATOR_ROADMAP, Registry, RegistryError
from .repair import Repair, RepairReport, repair_to_gate_a

__all__ = [
    "GateResult",
    "OPERATOR_ROADMAP",
    "Registry",
    "RegistryError",
    "Repair",
    "RepairReport",
    "gate_a",
    "gate_b",
    "repair_to_gate_a",
]
__version__ = "0.1.0"
