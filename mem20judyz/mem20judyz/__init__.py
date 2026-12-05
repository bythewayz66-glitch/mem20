"""mem20judyz — Judy / FSMER attestation for the mem20 governance chain.

Judy audits a roadmap candidate against the FSMER governance rules and
issues a checksum-bound attestation. She repairs nothing and she cannot
write to the registry; Patricia alone registers. An attestation is bound to
the exact candidate bytes it was issued for and is never reused.
"""

from .attest import (
    ATTESTOR,
    Attestation,
    CheckResult,
    Verification,
    attest_candidate,
    attestation_store_dir,
    load_attestation,
    run_checks,
    verify_attestation,
)
from .model import (
    VALID_PROVENANCE,
    VALID_STATUSES,
    find_estate_root,
    load_candidate,
    normalize_candidate,
    normalize_phase,
    sha256_bytes,
    sha256_file,
)

__all__ = [
    "ATTESTOR",
    "Attestation",
    "CheckResult",
    "VALID_PROVENANCE",
    "VALID_STATUSES",
    "Verification",
    "attest_candidate",
    "attestation_store_dir",
    "find_estate_root",
    "load_attestation",
    "load_candidate",
    "normalize_candidate",
    "normalize_phase",
    "run_checks",
    "sha256_bytes",
    "sha256_file",
    "verify_attestation",
]
__version__ = "0.1.0"
