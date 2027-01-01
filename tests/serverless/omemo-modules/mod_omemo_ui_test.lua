-- SPDX-License-Identifier: GPL-2.0-or-later
-- Test-only Prosody policy: isolate the requested profile and audit wire traffic.
local st = require "util.stanza"
local jid = require "util.jid"
local profile = assert(os.getenv("OMEMO_TEST_PROFILE"))
assert(profile == "legacy" or profile == "omemo2" or profile == "openpgp" or profile == "openpgp-ox" or profile == "otr")
local modern = "urn:xmpp:omemo:2"
local legacy = "eu.siacs.conversations.axolotl"
local pgp = "jabber:x:encrypted"
local ox = "urn:xmpp:openpgp:0"
local expected = profile == "legacy" and legacy or (profile == "openpgp" and pgp or (profile == "openpgp-ox" and ox or modern))

local function restrict_pep(event)
    local stanza = event.stanza
    if stanza.attr.type ~= "get" and stanza.attr.type ~= "set" then return end
    local pubsub = stanza:get_child("pubsub", "http://jabber.org/protocol/pubsub")
        or stanza:get_child("pubsub", "http://jabber.org/protocol/pubsub#owner")
    if not pubsub then return end
    for child in pubsub:childtags() do
        local node = child.attr.node or ""
        if profile == "legacy" and node:sub(1, #modern) == modern then
            event.origin.send(st.error_reply(stanza, "cancel", "feature-not-implemented"))
            return true
        end
    end
end

-- A PEP IQ addressed to the local account may use the /self route.
for _, route in ipairs({ "pre-iq/bare", "pre-iq/full", "pre-iq/host", "iq/self" }) do
    module:hook(route, restrict_pep, 1000)
end

local function audit_message(event)
    local stanza = event.stanza
    local from, to = jid.bare(stanza.attr.from), jid.bare(stanza.attr.to)
    if to == "files@rooms.localhost" then
        local outer = tostring(stanza)
        if outer:find("shared-room-", 1, true) or outer:find("omemo-ui-", 1, true) or outer:find("psi-omemo-", 1, true)
            or outer:find("omemo-test-", 1, true) or stanza:get_child("replace", "urn:xmpp:message-correct:0") then
            module:log("error", "OMEMO_UI_PLAINTEXT_FILE %s %s", from, to)
        end
        for _, ns in ipairs({ modern, legacy }) do
            if stanza:get_child("encrypted", ns) then
                module:log("info", "OMEMO_UI_MUC %s %s %s", from, stanza.attr.type, ns)
                if ns ~= expected then
                    module:log("error", "OMEMO_UI_WRONG_ROOM_PROFILE %s %s", from, ns)
                end
            end
        end
        return
    end
    if not ((from == "user01@localhost" and to == from)
        or (from == "user01@localhost" and to == "user02@localhost")
        or (from == "user02@localhost" and to == "user01@localhost")) then return end
    if stanza:get_child("rtt", "urn:xmpp:rtt:0") then
        module:log("error", "OMEMO_UI_PLAINTEXT_RTT %s %s", from, to)
    end
    local body = stanza:get_child_text("body") or ""
    if body:find("omemo-ui-", 1, true) or body:find("otr-ui-first-contact-", 1, true) then
        module:log("error", "OMEMO_UI_PLAINTEXT %s %s", from, to)
    end
    local outer = tostring(stanza)
    if outer:find("omemo-ui-first-contact-alice", 1, true) then
        module:log("error", "OMEMO_UI_PLAINTEXT_FORWARD %s %s", from, to)
    end
    if from == "user02@localhost" and outer:find("forward-plain-source", 1, true) then
        local structured = stanza:get_child("forwarded", "urn:xmpp:forward:0") ~= nil
        module:log("info", "FORWARD_PLAIN_WIRE structured=%s", tostring(structured))
    end
    if outer:find("aesgcm://", 1, true) or outer:find("psi-omemo-", 1, true) or outer:find("omemo-test-alice.png", 1, true)
        or outer:find("omemo-test-bob.png", 1, true) then
        module:log("error", "OMEMO_UI_PLAINTEXT_FILE %s %s", from, to)
    end
    if stanza:get_child("openpgp", ox) and not stanza:get_child("body") then
        module:log("info", "OX_BODYLESS_WIRE %s %s", from, to)
    end
    if body:find("private RTT ", 1, true) then
        module:log("error", "OMEMO_UI_PLAINTEXT_RTT %s %s", from, to)
    end
    if profile == "otr" and body:sub(1, 5) == "?OTR:" then
        module:log("info", "OMEMO_UI_WIRE %s %s urn:xmpp:otr:0", from, to)
        if stanza:get_child("no-store", "urn:xmpp:hints") then
            local eme = stanza:get_child("encryption", "urn:xmpp:eme:0")
            if not eme or eme.attr.namespace ~= "urn:xmpp:otr:0"
                or not stanza:get_child("private", "urn:xmpp:carbons:2")
                or not stanza:get_child("no-copy", "urn:xmpp:hints")
                or not stanza:get_child("no-permanent-store", "urn:xmpp:hints") then
                module:log("error", "OMEMO_UI_WRONG_PROFILE OTR RTT missing privacy hints")
            end
            module:log("info", "OTR_RTT_WIRE %s %s", from, to)
        end
    end
    for _, ns in ipairs({ modern, legacy, pgp, ox }) do
        if stanza:get_child(ns == pgp and "x" or (ns == ox and "openpgp" or "encrypted"), ns) then
            module:log("info", "OMEMO_UI_WIRE %s %s %s", from, to, ns)
            if stanza:get_child("no-permanent-store", "urn:xmpp:hints")
                and not stanza:get_child("store", "urn:xmpp:hints") then
                module:log("info", "CONTACT_NO_ARCHIVE %s %s %s", from, to, ns)
            end
            if profile == "otr" or ns ~= expected then
                module:log("error", "OMEMO_UI_WRONG_PROFILE %s", ns)
            end
        end
    end
end

module:hook("pre-message/bare", audit_message, 1000)
module:hook("pre-message/full", audit_message, 1000)
