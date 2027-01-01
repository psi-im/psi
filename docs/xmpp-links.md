# XMPP links

Open a room in a specific account from a shell:

```sh
psi --account=me@example.org --uri='xmpp:lounge@conference.example.org?join'
```

Use the bare JID of exactly one enabled account. Add `--profile=Work` before
`--account` to select a profile. Put `--uri` last. Psi ignores subsequent
arguments. Run one command per room. The selected account has up to 60 seconds
to come online. Psi never substitutes a different account for this request.
A room address ending in `/Nick?join` selects a nickname.

Without `--account`, opening a join link shows the normal join dialog.
A link cannot specify the local account. Credentials in command lines may
be visible in shell history and process listings.

## System integration

- On macOS, open the installed app and use the XMPP links button in Options → Application.
- On Windows, install Psi or Psi+ and choose the XMPP protocol in Default Apps.
  The installer registers each application separately. Versioned installations
  use PsiLauncher.exe so the association survives updates.
- On Linux, the desktop entry advertises `x-scheme-handler/xmpp`.

Test a cold start and an already running app with
`xmpp:friend@example.org?message;body=Hello%20there` and
`xmpp:lounge@conference.example.org?join`. Check that the first link only
prefills a message and the second lets you review the room before joining.
