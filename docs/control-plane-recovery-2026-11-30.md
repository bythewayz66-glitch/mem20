# Control plane recovery — 2026-11-30

`control.mem20.com` was showing "No session secret is configured" on the
login screen, with password sign-in disabled. This note records where the
control plane lives, what broke, what was done, and how to rotate the secret.
No secret values are recorded here, ever.

## Where it lives

- **Source (repo):** `mem20controlz/` — FastAPI app
  (`mem20controlz/mem20controlz/app.py`, `auth.py`) serving the built
  frontend from `mem20controlz/mem20controlz/static/` (Vite build of
  `mem20controlz/mem20controlz/web/`). The live asset hash
  `index-DAlfCIYL.js` matches the repo build byte-for-byte.
- **Host:** jnet1. Checkout at `/opt/mem20` (deployed `auth.py`/`app.py`
  md5-identical to repo HEAD `be8e502` at recovery time — no rebuild or
  redeploy was needed).
- **Service:** `mem20controlz.service`, `127.0.0.1:8890`
  (`/root/.venv/bin/python -m mem20controlz --host 127.0.0.1 --port 8890`).
  Running since 2026-11-11; the recovery did not restart it.
- **Public path:** Cloudflare DNS `control.mem20.com` is a proxied CNAME to
  the Cloudflare Tunnel `82f029bf-249d-4a57-92f6-027727c5c719.cfargotunnel.com`
  (created 2026-11-26). On jnet1, `cloudflared-mem20-control.service`
  forwards to `http://127.0.0.1:8890`.
- **Auth design:** see `mem20controlz/README.md` ("Authentication"). Single
  admin password, HMAC-signed 12h session cookie. Three admission layers:
  Cloudflare Access (only when `CONTROL_TRUST_CF_ACCESS=1`; it is `0` in the
  unit), admin session cookie, or genuine loopback with no proxy headers.

## Root cause

The service reads its credentials from `/opt/mem20/secrets/.env` on jnet1
(file wins over environment, re-read on every request — see
`mem20controlz/mem20controlz/auth.py`). At recovery time that file contained
only the three Stripe keys (`STRIPE_PUBLISHABLE_KEY`, `STRIPE_SECRET_KEY`,
`STRIPE_WEBHOOK_SECRET`; last modified 2026-11-27 18:56) and **zero**
`MEM20_CONTROL_*` lines. Both `MEM20_CONTROL_SECRET` and
`MEM20_CONTROL_PASSWORD` were gone — the file was evidently rewritten when
the Stripe keys were installed and the control-plane lines were not carried
over. The app then failed closed exactly as designed: `/api/auth/status`
reported `password_configured: false, secret_configured: false`, the login
screen showed the missing-secret notice, and `POST /api/auth/login`
returned 503 after a correct password (or 401 with no password configured).

## What was done (2026-11-30, on jnet1 only — no repo code changed)

1. Backed up the secrets file to `/opt/mem20/secrets/.env.bak-20261130`
   (mode 600, same as the original).
2. Generated a fresh session secret on the host with
   `openssl rand -hex 32` and appended exactly one line,
   `MEM20_CONTROL_SECRET=<fresh 64-hex value>`, to
   `/opt/mem20/secrets/.env`. The value was never printed, written to the
   repo, or put in chat. File still mode 600, one secret line, 64 hex chars.
3. No service restart, no rebuild, no redeploy: the auth module re-reads
   the file per request, so the fix took effect immediately.
4. Verified live: `GET https://control.mem20.com/api/auth/status` now
   reports `secret_configured: true` (service uptime uninterrupted), and
   the missing-secret notice is gone. `password_configured` is still
   `false` until the admin password step below is done.

## How to rotate the secret

On jnet1, as root (never commit the value anywhere):

```sh
printf 'MEM20_CONTROL_SECRET=%s\n' "$(openssl rand -hex 32)" \
  > /tmp/new-control-secret   # hold the value only in this temp file
# Replace the old MEM20_CONTROL_SECRET line in /opt/mem20/secrets/.env
# with the new line, remove /tmp/new-control-secret, then confirm:
curl -s https://control.mem20.com/api/auth/status
# expect "secret_configured":true
```

No restart is needed — rotation takes effect on the next request. Note the
file wins over the process environment, so a stale value snapshotted into
the environment at boot cannot override the file. Rotating the secret
invalidates all outstanding session cookies (they are HMAC-signed with it);
anyone signed in must log in again.

## Admin login — still pending at recovery time

The app has no password-set or reset flow and no user table: the admin
password is a single value, `MEM20_CONTROL_PASSWORD`, in
`/opt/mem20/secrets/.env` on jnet1. Jesse must choose the password himself
on Muse's Secure Vault capture page — nobody else may pick, show, or store
it. Once captured, place it in the file as one line,
`MEM20_CONTROL_PASSWORD=<value chosen by Jesse>`, keeping the file mode
600. No restart is needed; `/api/auth/status` will then report
`password_configured: true` and the login screen will accept it. Until
then the login screen correctly shows "No admin password is configured"
and password sign-in stays disabled — that is the designed fail-closed
state, not a fault.

## Guardrails for next time

- `/opt/mem20/secrets/.env` is the single home for estate secrets. Any
  rewrite of it must preserve every existing key — append or edit in place,
  never regenerate the file from a subset of keys. That is how both
  control-plane credentials were lost.
- Never put a secret value in the repo, in chat, or in a report. Locations
  and key names only.
