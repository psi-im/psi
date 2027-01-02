-- One disposable account per Prosody instance. Observe the wire without logging secrets.
local st = require "util.stanza";
local mode = module:get_option_string("recovery_case");
local fast = (mode == "revoked" or mode == "restart") and module:depends("sasl2_fast");
local sm = "urn:xmpp:sm:3";
local bind = "urn:xmpp:bind:0";
local tokens = "urn:xmpp:fast:0";
local expected_agent = module:get_option_string("account_id");
if mode == "disabled" or mode == "custom" then expected_agent = nil; end
local session, silent, probed;
local logins = 0;

local function record(event)
    module:log("info", "ACCOUNT_TEST %s", event);
end

module:hook_tag("urn:ietf:params:xml:ns:xmpp-sasl", "auth", function ()
    record("sasl1");
end, 200);

module:hook_tag(sm, "resume", function ()
    record("standalone-resume");
end, 200);

module:hook_tag("urn:xmpp:sasl:2", "authenticate", function (_, auth)
    local agent = auth:get_child_attr("user-agent", nil, "id");
    if agent ~= expected_agent then
        record("wrong-agent");
    end
    if auth:get_child("bind", bind) then record("bind2"); end
    if auth:get_child("resume", sm) then record("resume"); end
    if auth:get_child("request-token", tokens) then record("request-token"); end
    record(auth:get_child("fast", tokens) and "fast" or "regular");
end, 200);

module:hook("sasl2/c2s/failure", function ()
    record("rejected");
end, 200);

module:hook("iq/self/jabber:iq:roster:query", function (event)
    if event.stanza.attr.type == "get" then record("roster"); end
end, 200);

local function ping(id)
    session.send(st.iq({ from = module.host, to = session.full_jid, type = "get", id = id })
        :tag("ping", { xmlns = "urn:xmpp:ping" }));
end

module:hook("pre-presence/bare", function (event)
    if event.stanza.attr.to or event.stanza.attr.type then return; end
    record("presence");
    if mode == "restart" then
        session = event.origin;
        logins = logins + 1;
        if logins == 2 then
            fast.revoke_fast_tokens(session.username, session.client_id);
        end
        ping("after");
        return;
    end
    if session then
        if mode == "reconnect" and session ~= event.origin then
            session = event.origin;
            ping("after");
        end
        return;
    end
    session = event.origin;
    if mode == "explicit" and session.resource ~= "psi-runtime" then record("wrong-resource"); end
    if mode == "disabled" then
        if session.smacks then record("unexpected-sm"); end
        ping("after");
        return;
    end
    module:add_timer(0.2, function ()
        if mode == "revoked" then
            fast.revoke_fast_tokens(session.username, session.client_id);
        end
        if mode == "reconnect" then
            session.conn:close();
        else
            silent = true;
        end
    end);
end, 200);

-- Leave TCP open but suppress acknowledgements. PsiAccount must detect the
-- silent stream and trigger Iris recovery without an explicit test callback.
module:hook_tag(sm, "r", function (origin)
    if silent and origin == session then
        if not probed then record("probe"); end
        probed = true;
        return true;
    end
end, 200);

module:hook("smacks-hibernation-start", function (event)
    if mode == "restart" or event.origin ~= session then return; end
    silent = false;
    record("suspended");
    if mode ~= "reconnect" then ping("queued"); end
end);

module:hook("smacks-hibernation-end", function (event)
    if event.resumed ~= session then record("wrong-session"); end
    record("resumed");
end);

module:hook("iq-result/host/queued", function (event)
    if event.origin ~= session then record("wrong-origin"); end
    record("queued-reply");
    ping("after");
    return true;
end);

module:hook("iq-result/host/after", function (event)
    if event.origin ~= session then record("wrong-origin"); end
    record("live-reply");
    module:add_timer(0.5, function () record("done"); end);
    return true;
end);
