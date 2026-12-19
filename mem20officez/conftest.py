"""Package conftest: hermetic vs the host proxy environment.

OfficeServer constructs httpx.AsyncClient() at init; a sandbox NO_PROXY
with bracketed IPv6 entries ("[::1]") makes httpx raise InvalidURL while
constructing it, failing route/health tests that never touch the network.
The estate root conftest sanitizes this for whole-estate runs but does not
load when mem20officez is the pytest rootdir (the CI officez job), so
apply the same correction here.
"""

import os

for _var in ("NO_PROXY", "no_proxy"):
    _entries = [e.strip() for e in os.environ.get(_var, "").split(",")]
    _entries = [e for e in _entries if e and "[" not in e and "]" not in e]
    for _loop in ("localhost", "127.0.0.1"):
        if _loop not in _entries:
            _entries.append(_loop)
    os.environ[_var] = ",".join(_entries)
