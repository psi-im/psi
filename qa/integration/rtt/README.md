# Isolated live RTT fixture

Use fictional accounts only. This intentionally unencrypted server belongs on
loopback, never a public interface. Docker must bind both published ports to
127.0.0.1. The source accounts/passwords are public test values.

From the repository root, with Docker available:

```sh
docker run -d --name psi-rtt-local -p 127.0.0.1:55322:5222 -p 127.0.0.1:55280:5280 -v "$PWD/qa/integration/rtt/prosody.cfg.lua:/etc/prosody/prosody.cfg.lua:ro" prosodyim/prosody@sha256:a16187c6d836237a507184985c902cd4e58267390df23ebd6d111b0c30916d01
docker exec psi-rtt-local prosodyctl register psi localhost rtt-local-only
docker exec psi-rtt-local prosodyctl register stanza localhost rtt-local-only
cd tests/xep0301
npm ci --ignore-scripts
cd ../..
NODE_PATH="$PWD/tests/xep0301/node_modules" node qa/integration/rtt/stanza-peer.cjs
```

On Windows set NODE_PATH through PowerShell's $env:NODE_PATH. The independent
peer is pinned by tests/xep0301/package.json and package-lock.json.

Start native Psi with a separate PSIDATADIR. Create only psi@localhost, password
rtt-local-only, resource psi, manual host 127.0.0.1, port 55322, encryption disabled
and plaintext authentication allowed for this loopback fixture. Disable local
history and keychain in that profile. Open a chat with bare stanza@localhost first.
The minimal server has no PEP/MAM, so related discovery/setup notices are expected.

GET http://127.0.0.1:55381 returns received messages, RTT packets, the independent
display, receipt IDs and errors. POST JSON supports start, draft (text), commit
(text), cancel, clear, disco (full to), and rtt (a StanzaJS rtt object). The mixed
operation sends a receipt request with optional id, body, subject and rtt fields.
Use it to check receipt delivery and draft completion through the live account.
For receipt probes, enable delivery receipts in the isolated Psi profile and
establish a mutual presence subscription between the fictional accounts. This
satisfies the existing Psi contact policy for automatic receipts. Optional to defaults to
psi@localhost. Use the actual native composer and checkbox for outgoing testing.

Verify opt-in, editing, Unicode, commit, transient reverse preview, sequence gap,
reset, cancel and disconnect. Stop only this peer, profile and container afterwards.
Do not modify other profiles/accounts/containers.
