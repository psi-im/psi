-- Disposable Prosody fixture: forget a real occupant without sending
-- unavailable presence. Normal room membership, ping and join handlers remain
-- active. Never enable this module on a non-test server.
local st = require "prosody.util.stanza";
local muc = module:depends("muc");
local ns = "urn:psi:test:muc-loss:0";
module:hook("iq-set/bare/" .. ns .. ":control", function(event)
    local stanza = event.stanza;
    local room = muc.get_room_from_jid(stanza.attr.to);
    if not room or room:get_affiliation(stanza.attr.from) ~= "owner" then
        module:send(st.error_reply(stanza, "auth", "forbidden"));
        return true;
    end
    local control = stanza:get_child("control", ns);
    local target = control.attr.jid;
    local occupant = target and room:get_occupant_by_real_jid(target);
    if control.attr.action == "forget" and occupant then
        occupant:remove_session(target);
        occupant.role = nil;
        room:save_occupant(occupant);
        assert(not room:get_occupant_by_real_jid(target), "fixture did not remove membership");
        module:log("info", "RC_MUC_FORGOT %s", target);
        occupant = nil;
    elseif control.attr.action ~= "check" then
        module:send(st.error_reply(stanza, "cancel", "item-not-found"));
        return true;
    end
    module:send(st.reply(stanza):tag("state", {xmlns = ns; joined = occupant and "true" or "false"}));
    return true;
end, 100);
