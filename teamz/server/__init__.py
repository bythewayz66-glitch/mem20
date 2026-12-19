"""teamz server package.

This __init__.py is load-bearing: without it ``server`` is a namespace
package, and a regular ``server.py`` module anywhere else on sys.path
(mcp/server.py, bridge/server.py) beats a namespace portion regardless of
path order. In a whole-estate pytest run that shadowed server.app and all
six teamz/server test files errored at collection.
"""
