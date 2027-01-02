# PsiAccount stream recovery

Run as an unprivileged Linux user with Python 3, OpenSSL, Prosody 13
(`prosody` and `prosodyctl` on PATH), Qt's offscreen platform plugin and
a Psi build with the matching bundled Iris and a TLS-capable QCA provider.

```sh
python3 -B qa/integration/account-recovery/run.py --psi build/psi/psi
```

Use `--case explicit` to run a single scenario. Alternatively configure
the application with `-DBUILD_TESTING=ON -DPSI_ENABLE_ACCOUNT_RECOVERY_TESTS=ON`,
build the client, and run `ctest --test-dir build -R '^account_recovery_' --output-on-failure`.

Each run creates its own localhost certificate, Prosody data directory,
loopback listener and Psi profile. The profile trusts only the test certificate
in addition to the client's usual trust store. Ordinary account reconnect is
disabled except in the dedicated reconnect case so it cannot hide a failed stream resume.

| Case | Expected behaviour |
| --- | --- |
| automatic | Bind 2, FAST with the account UUID and inline SM resume |
| explicit | Ordinary binding preserves the configured resource, then FAST resume |
| revoked | One rejected FAST attempt, then ordinary SASL2 with a new token request and inline resume |
| disabled | With SM off, Bind 2 still works and Psi requests no token |
| custom | Custom authentication enabled with the fixture username, no FAST, inline resume |
| legacy | Server without SASL2, ordinary SASL and standalone SM resume |
| reconnect | On TLS closure, ordinary account reconnect creates a new session with a fresh roster request and presence |

For the five SM recovery cases the server stops answering SM probes after
initial presence. The client must detect the silent connection and replace
the transport. Prosody queues a ping during hibernation and sends another
after the first reply.
The event trace checks the original session, one roster request, one initial
presence and a single response to each ping within the observation window.

## FAST across restarts

With a Qt 6 client built with QtKeychain and KWallet6 support, run
`python3 -B qa/integration/account-recovery/restart.py --psi build/psi/psi`.
This manual test needs dbus-run-session, Python D-Bus bindings and PyGObject.
It starts a private session bus and an in-memory KWallet test service.
Four separate client processes share a disposable profile and server.
The first requests a token, the second authenticates with it, the third
falls back to a password after revocation and the fourth uses the replacement.
The test also checks that the revoked entry was removed from the wallet.

Psi stores FAST credentials in a separate system keychain entry scoped to the
account UUID and bare JID. Password authentication must have a saved password
before Psi persists a newly issued token. Without an enabled keychain the
stream can still use an in-memory token for SM recovery.
