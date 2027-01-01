# Inline file placement in Psi

In the file sharing dialog, choose **Insert file at cursor** to put a file
inside a caption. Select the same file again to repeat it. Removing all its
placeholders leaves it in the upload list, so it will follow the caption.
Files without a position follow selection order. Encrypted sends keep the
existing caption and file layout.

## Wire format

For already uploaded files, Psi sends the text, sources and positions together
to preserve the composition in one message. This trades the separate source
messages recommended for legacy compatibility in
[XEP-0447 §4.2](https://xmpp.org/extensions/xep-0447.html) for a single readable
body. Each occurrence contributes a URL to the body. Adjacent occurrences have
no implicit separator, so a legacy linkifier may treat them as one link.
The URL list also travels as OOB. Psi prefers SFS for a directly addressed
resource advertising SFS, even if it also supports SIMS. A registered Jingle
session is included as a JinglePub source alongside available HTTP URLs.
Rooms, bare JIDs and resources without confirmed SFS support receive SIMS
alongside SFS. Psi also retains SIMS for individual files when it provides
an extra source or the only usable placement, including Jingle-only shares.

Each SFS fallback range selects one exact URL in the original body. Offsets
count Unicode code points and exclude the end. The first SIMS placement uses
Psi's existing inclusive UTF-16 convention. An attachment can own several
URLs and have several positions. A URL shared by distinct attachments cannot
locate either. Unmarked text, conflicting ranges and quoted reply text do
not supply positions. Pending files need usable sources before a new projection
can place them. This change does not join separate source-update stanzas.

## Interoperability check

URL matching is a proposed rendering convention in
[Psi #1234](https://github.com/psi-im/psi/issues/1234). A receiver can show
files separately. No new feature is advertised.

In an offline check, Slixmpp 1.17.0's XEP-0447 stanza classes decoded each
file-sharing element from the Iris round-trip test for both chat and groupchat.
Both filenames, inline dispositions, image MIME types and all three source URLs
were readable. Slicing the body independently with the three fallback ranges
gave A, B, A in both cases. Slixmpp's plugin supports outgoing SFS only, so
this checks XML compatibility and does not establish client rendering support.
