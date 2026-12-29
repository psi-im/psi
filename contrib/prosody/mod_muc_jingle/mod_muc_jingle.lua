-- SPDX-License-Identifier: MIT
-- Preserve the two c2s endpoints of a Jingle session across MUC IQ requests.
local muc = module:depends("muc");
local jid = require "util.jid";
local st = require "util.stanza";
local timeout = module:get_option_number("muc_jingle_timeout", 43200);
local limit = module:get_option_number("muc_jingle_max_sessions", 1024);
local stream_limit = limit * 8;
local ibb_ns = "http://jabber.org/protocol/ibb";
local transport_ns = "urn:xmpp:jingle:transports:ibb:1";
local rooms = setmetatable({}, { __mode = "k" });

local function unknown(origin, iq)
    origin.send(st.error_reply(iq, "cancel", "item-not-found")
        :tag("unknown-session", { xmlns = "urn:xmpp:jingle:errors:1" }));
    return true;
end

local function valid(room, route, now)
    return route.expires > now
        and room:get_occupant_jid(route.a) == route.nick_a
        and room:get_occupant_jid(route.b) == route.nick_b;
end

local function forget(state, key)
    state.streams[key] = nil;
    state.count = state.count - 1;
end

local function sweep(room, state, leaving)
    local now, count = os.time(), 0;
    local function stale(route)
        return leaving == route.a or leaving == route.b or not valid(room, route, now);
    end
    for key, stream in pairs(state.streams) do
        if stale(stream.route) then forget(state, key); end
    end
    for key, route in pairs(state.sessions) do
        if stale(route) then
            state.sessions[key] = nil;
        else
            count = count + 1;
        end
    end
    return count;
end

module:add_timer(60, function()
    for room, state in pairs(rooms) do sweep(room, state); end
    return 60;
end);

-- A single resource can leave without the nickname disappearing.
module:hook("muc-occupant-pre-leave", function(event)
    local state = rooms[event.room];
    if state then sweep(event.room, state, event.stanza.attr.from); end
end, -100);

module:hook("muc-occupant-left", function(event)
    local state = rooms[event.room];
    if state then sweep(event.room, state); end
end);
module:hook("muc-room-destroyed", function(event)
    rooms[event.room] = nil;
end);

local function reject(origin, iq, condition, kind)
    origin.send(st.error_reply(iq, kind or "cancel", condition));
    return true;
end

-- XEP-0261: the transport SID is independent of the Jingle SID. Reserve
-- all advertised IDs atomically, including replacements and extra streams.
local announces = {
    ["session-initiate"] = true; ["session-accept"] = true;
    ["content-add"] = true; ["content-accept"] = true;
    ["transport-replace"] = true; ["transport-accept"] = true; ["transport-info"] = true;
};

local function announce(state, pair, route, jingle, origin, iq)
    local pending, count = {}, 0;
    for content in jingle:childtags("content") do
        for transport in content:childtags("transport", transport_ns) do
            local sid = transport.attr.sid;
            if not sid or sid == "" or #sid > 1024 then
                return reject(origin, iq, "bad-request", "modify");
            end
            local key = pair .. sid;
            local stream = state.streams[key];
            if stream and stream.route ~= route then
                return reject(origin, iq, "conflict");
            elseif not stream and not pending[key] then
                count = count + 1;
                if state.count + count > stream_limit then
                    return reject(origin, iq, "resource-constraint", "wait");
                end
                pending[key] = { route = route };
            end
        end
    end
    for key, stream in pairs(pending) do state.streams[key] = stream; end
    state.count = state.count + count;
end

local function forward(room, occupant, target, origin, iq)
    local to = iq.attr.to;
    if target == occupant.jid then return; end
    -- Override only this request's occupant copy. Prosody still constructs
    -- its own opaque IQ id and handles replies with its version-specific logic.
    occupant.jid = target;
    local view = setmetatable({
        get_occupant_by_nick = function(_, address)
            if address == to then return occupant; end
            return room:get_occupant_by_nick(address);
        end;
    }, { __index = room });
    return room.handle_iq_to_occupant(view, origin, iq);
end

local function ibb(room, state, key, nick, occupant, origin, iq, op, now)
    local from = iq.attr.from;
    local stream = state.streams[key];
    if stream and not valid(room, stream.route, now) then
        forget(state, key);
        return reject(origin, iq, "item-not-found");
    end
    if not stream and op == "open" then
        -- Standalone XEP-0047 opens follow Prosody's primary selection.
        -- Track them too so orphaned data never falls back to a sibling.
        if state.count >= stream_limit then sweep(room, state); end
        if state.count >= stream_limit then
            return reject(origin, iq, "resource-constraint", "wait");
        end
        stream = { route = { a = from; b = occupant.jid; nick_a = nick;
            nick_b = iq.attr.to; accepted = true; expires = now + timeout } };
        state.streams[key] = stream;
        state.count = state.count + 1;
    end
    local route = stream and stream.route;
    if not route or not route.accepted or (from ~= route.a and from ~= route.b)
        or (route.ended and op ~= "close") then
        return reject(origin, iq, "item-not-found");
    end
    if op == "open" then
        if stream.open then return reject(origin, iq, "conflict"); end
        stream.open = true;
    elseif not stream.open then
        return reject(origin, iq, "item-not-found");
    elseif op == "close" then
        forget(state, key);
    end
    if not route.ended then route.expires = now + timeout; end
    return forward(room, occupant, from == route.a and route.b or route.a, origin, iq);
end

module:hook("iq/full", function(event)
    local iq, origin = event.stanza, event.origin;
    if iq.attr.type ~= "set" then return; end
    local jingle = iq.tags[1];
    if not jingle then return; end
    local op = jingle.attr.xmlns == ibb_ns and jingle.name;
    if op then
        if op ~= "open" and op ~= "data" and op ~= "close" then return; end
    elseif jingle.name ~= "jingle" or jingle.attr.xmlns ~= "urn:xmpp:jingle:1" then return; end
    local sid, action = jingle.attr.sid, jingle.attr.action;
    if not sid or sid == "" or not (op or action) then return; end

    local from, to = iq.attr.from, iq.attr.to;
    local room = muc.get_room_from_jid(jid.bare(to));
    if not room or room._data.destroyed then return; end
    local nick = room:get_occupant_jid(from);
    local occupant = room:get_occupant_by_nick(to);
    if not nick or not occupant or nick == to then return; end

    -- Never use initiator/responder attributes supplied by a client as addresses.
    if #sid > 1024 then
        return reject(origin, iq, "bad-request", "modify");
    end
    local first, second = nick, to;
    if first > second then first, second = second, first; end
    local pair = first .. "\0" .. second .. "\0";
    local key = pair .. sid;
    local state = rooms[room];
    if not state then
        state = { sessions = {}; streams = {}; count = 0 };
        rooms[room] = state;
    end
    local now = os.time();
    if op then return ibb(room, state, key, nick, occupant, origin, iq, op, now); end
    local routes = state.sessions;
    local route = routes[key];
    if route and not valid(room, route, now) then
        sweep(room, state);
        route = nil;
    end

    if action == "session-initiate" then
        if route then
            return reject(origin, iq, "conflict");
        end
        if sweep(room, state) >= limit then
            return reject(origin, iq, "resource-constraint", "wait");
        end
        -- The first offer follows Prosody's normal primary-session selection.
        route = { a = from; b = occupant.jid; nick_a = nick; nick_b = to;
            expires = now + math.min(timeout, 180) };
        if announce(state, pair, route, jingle, origin, iq) then return true; end
        routes[key] = route;
        return;
    end

    if not route or (from ~= route.a and from ~= route.b) then
        return unknown(origin, iq);
    end
    if announces[action] and announce(state, pair, route, jingle, origin, iq) then return true; end
    local target = from == route.a and route.b or route.a;
    if action == "session-terminate" then
        routes[key] = nil;
        -- Psi may send close after termination. Allow only that final IQ.
        route.ended = true;
        route.expires = now + math.min(timeout, 10);
        for id, stream in pairs(state.streams) do
            if stream.route == route and not stream.open then forget(state, id); end
        end
    elseif action == "session-accept" and from == route.b then
        route.accepted = true;
        route.expires = now + timeout;
    elseif route.accepted then
        route.expires = now + timeout;
    end

    return forward(room, occupant, target, origin, iq);
end, -1);
