# mod_muc_jingle

Keep Jingle IQ requests on the two resources that negotiated the session through a Prosody MUC. This is a server-side module. Clients need no extension.

## Install

Copy `mod_muc_jingle.lua` into a Prosody plugin directory. For example, put it in `/usr/local/lib/prosody/modules/` and include that directory in the global `plugin_paths`. Add `"muc_jingle"` to the existing module list on the MUC component.

```lua
-- Global settings
plugin_paths = { "/usr/local/lib/prosody/modules" }

Component "conference.example.org" "muc"
    modules_enabled = { "muc_jingle" }
    muc_jingle_max_sessions = 1024
    muc_jingle_timeout = 43200
```

Keep existing component options and other enabled modules. Run `prosodyctl check config` and reload the configuration. Install between calls or transfers. Routes are in memory and loading or reloading the module cannot reconstruct existing sessions.

## Behavior and limits

When Alice joins as the same nick from a phone and desktop, the phone may be the primary resource. If her desktop initiates a file request to Bob, Prosody routes the initial IQ result back to the desktop. Bob's session-accept is a new IQ set, which would normally go to Alice's phone.

The module remembers the actual sender and the primary destination of the initial offer. Both directions are keyed by room, occupant pair and SID. The module verifies current membership on every request and only overrides the primary resource on a per-request copy. Prosody handles IQ IDs, results and errors. The module uses the same policy in both room visibility modes, ignores client-supplied routing hints and never adds real JIDs to Jingle payloads. It does not scrub existing payloads or conceal ICE candidates.

- The initial offer still goes to the primary resource. The module cannot discover which device has a particular file or supports Jingle.
- Only Jingle IQ sets between distinct occupant addresses are handled. Non-Jingle traffic, including separate IBB data IQs, keeps normal routing.
- A duplicate live SID for the same pair gets conflict. Unknown, expired or mismatched follow-ups get unknown-session. Rejoin or nickname changes require a new negotiation.
- Session termination removes the route. Pending offers expire after at most 180 seconds. Accepted routes expire after 12 hours without Jingle signaling by default. Media packets do not refresh this timer. The configurable limits are per room, in sessions and seconds. SIDs longer than 1024 bytes are rejected.
- The module relies on Prosody's MUC occupant copy and IQ handler APIs. Run the integration test before deploying with a new Prosody version.

## Test

Run as an unprivileged user with Prosody, Python 3, Bash and GNU coreutils installed.

```sh
bash tests/run.sh
```

The test starts an isolated loopback-only server with temporary accounts, first without the module and then with it. Each run binds four real client streams across two accounts. The guest checks the actual presence for both moderators-only and public real-JID visibility. The suite reproduces the wrong-device error, interleaves sessions, checks ordinary IQ routing, IQ errors, sibling rejection, limits, termination, resource departure and expiry. The clients exercise signaling only. They do not transfer bytes or establish ICE connections.

Tested with Prosody 0.12.3 and 13.0.9.
