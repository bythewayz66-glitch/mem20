"""mem20retrycircuitbreakerz — retry circuit breaker for Teamz job stages.

After N consecutive failures of the same stage in the same job (default 3
in 10 minutes), the breaker trips: it emits an ``intervention-required``
event and halts further retries for that (job, stage) until manually reset.
"""

from .breaker import DEFAULT_THRESHOLD, DEFAULT_WINDOW_SECONDS, RetryCircuitBreaker, default_state_dir

__version__ = "0.1.0"
__all__ = [
    "DEFAULT_THRESHOLD",
    "DEFAULT_WINDOW_SECONDS",
    "RetryCircuitBreaker",
    "default_state_dir",
    "__version__",
]
