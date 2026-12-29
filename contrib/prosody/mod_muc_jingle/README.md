# mod_muc_jingle

Keep Jingle and IQ-mode IBB requests on the two resources that negotiated the session through a Prosody MUC. This is a server-side module. Clients need no extension.

## Install

Run `prosodyctl about` and copy `mod_muc_jingle.lua` into a listed custom plugin directory, such as `/var/lib/prosody/custom_plugins`. Only add a path if you choose a directory outside the list. For example, put it in `/usr/local/lib/prosody/modules/` and include that directory in the global `plugin_paths`. Add `"muc_jingle"` to the existing module list on the MUC component.

```lua
-- Global settings
plugin_paths = { "/usr/local/lib/prosody/modules" }

Component "conference.example.org" "muc"
    modules_enabled = { "muc_jingle" }
    muc_jingle_max_sessions = 1024
    muc_jingle_timeout = 43200
```

Keep existing component options and other enabled modules. Install between calls or transfers. Routes are in memory and loading or reloading the module cannot reconstruct existing sessions. For a running server, reload the configuration and explicitly load the module on the component. Replace the example host below. Use `module reload` instead of `module load` when upgrading.

```sh
prosodyctl check config && prosodyctl reload
prosodyctl shell module load muc_jingle conference.example.org
```

## Behavior and limits

When Alice joins as the same nick from a phone and desktop, the phone may be the primary resource. If her desktop initiates a file request to Bob, Prosody routes the initial IQ result back to the desktop. Bob's session-accept is a new IQ set, which would normally go to Alice's phone.

The module remembers the actual sender and the primary destination of the initial offer. Both directions are keyed by room, occupant pair and SID. The module verifies current membership on every request and only overrides the primary resource on a per-request copy. Prosody handles IQ IDs, results and errors. The module uses the same policy in both room visibility modes, ignores client-supplied routing hints and never adds real JIDs to Jingle payloads. It does not scrub existing payloads or conceal ICE candidates.

- The initial offer still goes to the primary resource. The module cannot discover which device has a particular file or supports Jingle.
- The module handles Jingle and IQ-mode IBB between distinct occupant addresses. It maps XEP-0261 transport SIDs to their Jingle endpoints and forwards XEP-0047 open, data and close IQs without decoding payloads. A standalone IBB open selects the primary destination and pins the endpoints too. Message-mode data is outside the module's scope.
- A stream requires an open before data. Siblings and orphaned data are rejected. A live IBB SID cannot be shared across sessions for the same nickname pair. After termination an open stream permits only a late close for up to ten seconds. The room holds at most eight times `muc_jingle_max_sessions` stream records.
- A duplicate live SID for the same pair gets conflict. Unknown, expired or mismatched follow-ups get unknown-session. Rejoin or nickname changes require a new negotiation.
- Session termination removes the route. Pending offers expire after at most 180 seconds. Accepted routes expire after 12 hours without Jingle signaling or IBB IQ activity by default. Out-of-band media packets do not refresh this timer. The configurable limits are per room, in sessions and seconds. SIDs longer than 1024 bytes are rejected.
- The module relies on Prosody's MUC occupant copy and IQ handler APIs. Run the integration test before deploying with a new Prosody version.

## Test

Run as an unprivileged user with Prosody, Python 3, Bash and GNU coreutils installed.

```sh
bash tests/run.sh
```

The test starts an isolated loopback-only server with temporary accounts, first without the module and then with it. Each run binds four real client streams across two accounts. The guest checks the actual presence for both moderators-only and public real-JID visibility. The suite reproduces the wrong-device error, interleaves sessions, checks ordinary IQ routing, IQ errors, sibling rejection, limits, termination, resource departure and expiry. The clients transfer two interleaved binary payloads of 262148 bytes each over IBB, compare the received bytes, reverse the account roles and check late close and orphaned data. No ICE connection is required.

Tested with Prosody 0.12.3 and 13.0.9.
