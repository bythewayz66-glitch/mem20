"""mem20accountz — customer accounts and entitlements for the shared hosted mem20.

One shared hosted instance: customers log in with a username and password,
and their entitlements — one per sellable shop/store SKU, derived from the
real catalogs — decide what they can use. Passwords are scrypt hashes only;
sessions are HMAC-signed tokens. The account store lives under the estate
store directory and is never committed to git.
"""

__version__ = "0.1.0"
__all__ = ["__version__"]
