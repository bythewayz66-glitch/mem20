try:
    from mem20episodicmemorygraphz.mem20episodicmemorygraphz.runtime import *  # noqa
    from mem20episodicmemorygraphz.mem20episodicmemorygraphz.runtime import main, serve  # noqa
except ImportError:
    # Absorbed layout: the finder maps the bare name to the inner package,
    # so the pre-absorption double import fails; fall back to it.
    import sys
    from pathlib import Path

    _repo = Path(__file__).resolve().parents[3]
    if str(_repo) not in sys.path:
        sys.path.insert(0, str(_repo))
    import mem20_absorbed

    mem20_absorbed.ensure_import_paths()
    from mem20episodicmemorygraphz.runtime import *  # noqa
    from mem20episodicmemorygraphz.runtime import main, serve  # noqa
