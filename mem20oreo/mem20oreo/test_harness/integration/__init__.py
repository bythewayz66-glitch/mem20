"""OREO integration tests: NL -> GIR -> interpret/compile agreement."""

from .runner import (
    STANDARD_CASES,
    IntegrationCase,
    IntegrationResult,
    run_case,
    run_integration,
)

__all__ = ["STANDARD_CASES", "IntegrationCase", "IntegrationResult",
           "run_case", "run_integration"]
