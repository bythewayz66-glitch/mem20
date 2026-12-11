"""Bundled runtime package for the installed mem20 distribution.

The MCP server source lives in the repo-root ``mcp/`` script directory.
At wheel-build time setuptools maps that directory to
``mem20_runtime/mcp/`` (see ``[tool.setuptools.package-dir]`` in
pyproject.toml), so an installed wheel carries the server as package
data under this package without turning ``mcp/`` into an importable
top-level package that would shadow the ``mcp`` SDK. ``launcher.py``
locates ``mem20_runtime/mcp`` via ``importlib.resources`` and runs
``mcp_server.py`` as a script, exactly like a repo checkout.

In a source checkout this package contains only this file; the server
is found at ``../mcp`` instead.
"""

__version__ = "4.0.0"
