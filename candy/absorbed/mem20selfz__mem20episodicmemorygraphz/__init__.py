"""Root shim for estate-root resolution."""
# Pre-absorption layout imported the inner package as a subpackage of the
# outer project dir (mem20episodicmemorygraphz.mem20episodicmemorygraphz).
# In the absorbed layout the finder maps the bare name to the inner package,
# so the double import fails and breaks collection of the whole suite.
# Fall back to the single import (installing the finder first).
try:
    from mem20episodicmemorygraphz.mem20episodicmemorygraphz import *  # noqa
    from mem20episodicmemorygraphz.mem20episodicmemorygraphz import __all__, __version__  # noqa
except ImportError:
    import sys
    from pathlib import Path

    _repo = Path(__file__).resolve().parents[3]
    if str(_repo) not in sys.path:
        sys.path.insert(0, str(_repo))
    import mem20_absorbed

    mem20_absorbed.ensure_import_paths()
    from mem20episodicmemorygraphz import *  # noqa
    from mem20episodicmemorygraphz import __all__, __version__  # noqa
