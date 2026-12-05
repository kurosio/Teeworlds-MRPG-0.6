# Editor Studio — security

A short threat model, the list of measures in place and a deployment checklist.
Implementation details are in `STRUCTURE.md` and in the code (`api/db-core.php` is the entry
point).

## Threat model

- **The administrator is trusted.** They have full access to the game database through the
  studio; the protection is built around their session and password, not against them.
- **The guest is untrusted.** A guest account may belong to an outsider. A guest never writes
  to the game database: their edits live in a browser draft and go to the administrator as a
  request; only the administrator applies them (`cr_apply()`, one transaction). The tabs
  available to a guest are set by the administrator, and the server checks the same list on
  every endpoint independently of the UI.
- **The network may be hostile**: other sites (CSRF), password brute force, forged proxy
  headers, session theft or fixation, spam with requests and messages.

## Measures in place

### Authentication and sessions

- Passwords use `password_hash`/`password_verify` (bcrypt). On login a dummy verify is always
  performed, so the response time does not reveal whether a login exists; outdated hashes are
  transparently rehashed.
- Guest password policy: at least 10 characters, at most 72 bytes (the bcrypt limit), valid
  UTF-8 — `editor_password_policy_error()`. The UI has a generator of strong passwords.
- Login attempts are limited by counters in the SQLite storage (not in the session): per IP and
  per "IP + login" pair, with `Retry-After`.
- Session: idle timeout 12 hours, absolute lifetime 7 days (settings `session_idle_seconds` /
  `session_absolute_seconds`, values are clamped), cookie `SameSite=Strict`, `HttpOnly`,
  `Secure` over HTTPS, `path` narrowed to the studio directory. The session ID is rotated on
  login, logout and expiry (there is no periodic rotation on purpose: parallel requests from
  iframes would break each other).
- Guest sessions are invalidated by the session version of the account: a password change,
  disabling the account, "End all active sessions of the account" and the expiry of the
  account take effect immediately.

### CSRF and writes

- Every POST requires the header `X-Editor-CSRF` with the session token (synchronizer token,
  compared with `hash_equals`). The token is issued by `GET api/auth.php?action=csrf` and by the
  status/login/logout responses; it is rotated on login and logout. The client
  (`editor-core/http.js`) caches the token in `sessionStorage`, refreshes it on
  `403 csrf_token` and repeats the request once (the server rejects such a request before
  processing, the repeat is safe). Parallel requests share the token refresh; the cancellation
  of one client does not break the others. A late 403 does not erase an already rotated token,
  and a cancelled write is not sent again. The token is bound to the same-origin API path.
- In addition, writes are allowed only as a JSON-POST from the same origin
  (`require_same_origin_json_post`). GET endpoints do not change state (the "read" mark is the
  POST `mark_read`).

### Integrity of records

- Generic CRUD accepts only decimal IDs within the signed INT range; ID 0 is allowed only for
  the built-in world.
- An update compares and changes the row under the `FOR UPDATE` lock in one transaction; a
  delete takes a full copy of the row under the same lock. A missing record gives
  404 `record_not_found`, not a false success.
- History is written after a successful commit; a journal error does not roll back data that is
  already saved. On an exception the open transaction is rolled back.

### Guest authorization

- Ownership of a request is determined only by the ID of the guest account from the session;
  requests of others answer 404 without leaking the fact of existence.
- Server-side whitelist of resources by the tabs of the account; a guest gets 403 on any write
  outside the request system (`guest_action_guard`).

### Limits, idempotency, audit

- Global limits (requests under review, submit cooldown, operations in a request) can be
  overridden for a specific account; the values are normalized and clamped on the server
  (`guest_effective_limits()`).
- The rate of preview/submit/message is limited by counters in the storage per account (not per
  session — a new session does not reset the limit); 429 responses carry `retry_after` and the
  `Retry-After` header.
- Submitting a request is idempotent: the client sends an `idempotency_key` that is stable for
  the current content of the draft; a repeat (double click, lost response, repeat after the
  cooldown) returns the already created request instead of a duplicate (table `submit_keys`).
- Audit log (`audit_log`, 5000 records are kept): logins, changes of guest accounts,
  submit/revisions/withdrawal, administrator decisions (including bulk and forced apply),
  settings changes. The administrator has the tab "Audit log" with search.
- A forced apply (`force`) over a changed database requires a comment: it stays with the guest
  and in the audit.
- The history of changes of the game database (`api/db-history.php`) is available **only to the
  administrator**: it stores the previous values of fields, including voucher codes and rewards.
  The tab is not issued to a guest (there is no key in the catalog of guest tabs), the endpoint
  requires the administrator role. Reverting a change is a JSON-POST with a CSRF token and an
  Origin check; the revert itself is also written to the audit log (`history.revert`).

### Network and headers

- Client IP: `X-Forwarded-For`/`X-Real-IP` are taken into account only when `REMOTE_ADDR`
  belongs to the trusted proxies (setting `trusted_proxies` or env
  `EDITOR_STUDIO_TRUSTED_PROXIES`; the list is empty by default and the headers are not
  trusted). The pure logic is `editor_resolve_client_ip()`.
- Icons and libraries are local (`vendor/`), fonts are system fonts — web fonts are not loaded.
  Headers: `nosniff`, `Referrer-Policy: same-origin`, `X-Frame-Options: SAMEORIGIN`,
  `Permissions-Policy`. CSP is not set: the editor needs external services — for example, the
  skin preview is loaded into an `<img>` directly from the address of the `skins_api` setting.
- Errors are returned to the client through `editor_safe_message()`: SQL details and stacks do
  not leak, the details are written to the server log. API errors have stable `code` fields
  (for example, `csrf_token`, `session_expired`).

## Known limitations

- The editor pages use inline code and CSP is not applied, so the protection from XSS rests
  entirely on consistent escaping of the output (`esc()`).
- The guest draft is stored in the browser's `localStorage` in plain form. On a shared computer
  the guest must log out; there is an export to a file to move the draft.
- `Secure` on the session cookie is set when PHP sees HTTPS. Behind a TLS-terminating proxy
  make sure that PHP receives `HTTPS=on` (for example, through `fastcgi_param HTTPS on`),
  otherwise the cookie is sent without the flag.

## Deployment checklist

1. **HTTPS is mandatory** outside localhost: the administrator password and the session cookie
   must not travel in plain text. Behind a proxy — see the limitation about `Secure` above; an
   HSTS header is prepared in `apache-config.conf`.
2. **The administrator password** is set during initialization
   (`php tools/init-db.php --password=…`); without a password the login is closed.
3. **`data/` is not accessible from outside**: the directory holds the SQLite database of the
   studio and the configs. Check that the web server returns 403/404 for
   `data/editor-studio.sqlite` and `data/db-config.json` (the rules are in
   `apache-config.conf`).
4. **Proxy**: if the studio stands behind a reverse proxy and real IPs are needed in the audit
   and the limits, list the proxies in the `trusted_proxies` setting or in env
   `EDITOR_STUDIO_TRUSTED_PROXIES=10.0.0.0/8,...`. Do not trust the headers "just in case" —
   an empty list is safer.
5. **Guest access** is turned off with the global switch if guests are not needed; give the
   accounts the minimum tabs, an expiry date and individual limits. Deleted or disabled
   accounts lose access immediately.
6. **PHP**: `display_errors=Off`, `log_errors=On` in production; `pdo_sqlite` enabled; the
   `data/` directory is writable only by the PHP user.
7. **Backup**: `data/editor-studio.sqlite` (+ `-wal`/`-shm` for a hot copy) — it holds the
   accounts, the requests and the audit. The game database is backed up separately (tab
   «Database»).
8. **Before an update** run the checks from the studio folder: `npm test`,
   `node tools/check.mjs`, `node tests/php-harness.mjs`.

## Reporting a problem

Found a vulnerability — do not publish the details before it is fixed: write to the server
administrator directly, attaching the steps to reproduce and, if available, the audit log
records around the incident.
