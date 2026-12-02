# mem20accountz

Customer accounts and entitlements for the shared hosted mem20. One hosted
instance; customers log in with a username and password, and their
entitlements decide what they can use.

## What it is

- **Accounts** — a JSON store (`accounts.json` under the estate store
  directory, default `<estate>/store/accounts/`). It holds scrypt password
  hashes only, never plaintext. Writes are atomic (temp file + rename) under
  an `fcntl` lock, because the shop and the store are two processes sharing
  one account store. The store directory is mode 0700, the file 0600.
- **Passwords** — stdlib scrypt, per-user random salt, modular
  `scrypt$n=…$salt$hash` form. Five consecutive wrong passwords lock the
  account for fifteen minutes; a correct password clears the counter.
- **Sessions** — HMAC-SHA256 signed tokens, 30-day expiry, no server-side
  session table, so either shop process accepts a token the other issued.
  The secret lives in `<store>/session_secret` (mode 0600, created once) or
  `MEM20ACCOUNTZ_SESSION_SECRET`. Disabling an account kills its sessions.
- **Entitlements** — one per sellable SKU, derived from the real shop
  catalogs (`mem20shopz/mem20shopz/catalog.json` and `catalog-store.json`),
  never from a copied list. Today that is 19 shop SKUs + 27 store SKUs = 46
  entitlements. A SKU id appearing in both catalogs with different names is
  a hard error.

## CLI

Passwords are never a command-line argument. Pipe one line on stdin, or let
the CLI prompt with `getpass` when stdin is a terminal.

```sh
mem20-account create --username Jammee        # password via stdin/prompt
mem20-account grant --username Jammee --all   # every entitlement
mem20-account grant --username Jammee --entitlement team
mem20-account revoke --username Jammee --entitlement team
mem20-account list
mem20-account show --username Jammee
mem20-account check --username Jammee         # verify a password, exit 0/1
mem20-account entitlements                    # the entitlement catalog
mem20-account set-password --username Jammee
```

`--store-dir` overrides the store location. `MEM20ACCOUNTZ_STORE_DIR`,
`MEM20ACCOUNTZ_SESSION_SECRET`, and `MEM20ACCOUNTZ_CATALOGS` (comma-separated
catalog paths) override the defaults the same way.

## HTTP

The shop (`mem20shopz`) exposes the login surface; see
`mem20shopz/mem20shopz/accounts_api.py`:

- `POST /api/accounts/login` — `{username, password}` → `{username, token,
  entitlements}`; 401 on a wrong password or unknown user, 423 while locked.
- `GET /api/accounts/me` — `Authorization: Bearer <token>` → account +
  entitlements; 401 on a bad, expired, or disabled-account token.
- `GET /api/accounts/entitlements` — the public entitlement catalog.

## v1 boundary

v1 is identity + entitlements + login, enforced at the login/API layer. It
does **not** filter the 546-tool MCP surface per user inside the MCP server —
that is the next step, and it is not claimed here.
