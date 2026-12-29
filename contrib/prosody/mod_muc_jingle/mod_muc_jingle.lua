-- SPDX-License-Identifier: MIT
-- Preserve the two c2s endpoints of a Jingle session across MUC IQ requests.
local muc = module:depends("muc");
local jid = require "util.jid";
local st = require "util.stanza";
local timeout = module:get_option_number("muc_jingle_timeout", 43200);
local limit = module:get_option_number("muc_jingle_max_sessions", 1024);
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

local function sweep(room, routes, leaving)
    local now, count = os.time(), 0;
    for key, route in pairs(routes) do
        if leaving == route.a or leaving == route.b or not valid(room, route, now) then
            routes[key] = nil;
        else
            count = count + 1;
        end
    end
    return count;
end

module:add_timer(60, function()
    for room, routes in pairs(rooms) do sweep(room, routes); end
    return 60;
end);

-- A single resource can leave without the nickname disappearing.
module:hook("muc-occupant-pre-leave", function(event)
    local routes = rooms[event.room];
    if routes then sweep(event.room, routes, event.stanza.attr.from); end
end, -100);

module:hook("muc-occupant-left", function(event)
    local routes = rooms[event.room];
    if routes then sweep(event.room, routes); end
end);
module:hook("muc-room-destroyed", function(event)
    rooms[event.room] = nil;
end);

module:hook("iq/full", function(event)
    local iq, origin = event.stanza, event.origin;
    if iq.attr.type ~= "set" then return; end
    local jingle = iq.tags[1];
    if not jingle or jingle.name ~= "jingle" or jingle.attr.xmlns ~= "urn:xmpp:jingle:1" then return; end
    local sid, action = jingle.attr.sid, jingle.attr.action;
    if not sid or sid == "" or not action then return; end

    local from, to = iq.attr.from, iq.attr.to;
    local room = muc.get_room_from_jid(jid.bare(to));
    if not room or room._data.destroyed then return; end
    local nick = room:get_occupant_jid(from);
    local occupant = room:get_occupant_by_nick(to);
    if not nick or not occupant or nick == to then return; end

    -- Never use initiator/responder attributes supplied by a client as addresses.
    if #sid > 1024 then
        origin.send(st.error_reply(iq, "modify", "bad-request"));
        return true;
    end
    local first, second = nick, to;
    if first > second then first, second = second, first; end
    local key = first .. "\0" .. second .. "\0" .. sid;
    local routes = rooms[room];
    local route = routes and routes[key];
    local now = os.time();
    if route and not valid(room, route, now) then
        routes[key], route = nil, nil;
    end

    if action == "session-initiate" then
        if route then
            origin.send(st.error_reply(iq, "cancel", "conflict"));
            return true;
        end
        if not routes then
            routes = {};
            rooms[room] = routes;
        end
        if sweep(room, routes) >= limit then
            origin.send(st.error_reply(iq, "wait", "resource-constraint"));
            return true;
        end
        -- The first offer follows Prosody's normal primary-session selection.
        routes[key] = { a = from; b = occupant.jid; nick_a = nick; nick_b = to;
            expires = now + math.min(timeout, 180) };
        return;
    end

    if not route or (from ~= route.a and from ~= route.b) then
        return unknown(origin, iq);
    end
    local target = from == route.a and route.b or route.a;
    if action == "session-terminate" then
        routes[key] = nil;
    elseif action == "session-accept" and from == route.b then
        route.accepted = true;
        route.expires = now + timeout;
    elseif route.accepted then
        route.expires = now + timeout;
    end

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
end, -1);
