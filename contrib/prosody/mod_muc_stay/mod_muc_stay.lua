-- SPDX-License-Identifier: MIT
-- A private, directed MUC resource. No roster presence, client binding or message archive.
local st = require "prosody.util.stanza";
local jid = require "prosody.util.jid";
local id = require "prosody.util.id";
local users = require "prosody.core.usermanager";
local pep = module:depends "pep";
local index = module:open_store("muc_stay");
local ns = "https://psi-im.org/protocol/muc-stay/0";
local bookmarks = "urn:xmpp:bookmarks:1";
local muc = "http://jabber.org/protocol/muc";
local limit = module:get_option_integer("muc_stay_max_rooms", 50, 1);
local interval = module:get_option_integer("muc_stay_ping_interval", 120, 5);
local accounts, resources = {}, {};
module:add_feature(ns);

local function leave(entry)
    if not entry then return; end
    entry.leaving = true;
    if not entry.blocked then
        module:send(st.presence({ from = entry.from; to = entry.to; type = "unavailable" }));
    end
    resources[entry.from] = nil;
end

local function stop(username, forget)
    local rooms = accounts[username];
    accounts[username] = nil;
    for _, entry in pairs(rooms or {}) do leave(entry); end
    if forget then index:set(username, nil); end
end

local function join(entry)
    entry.pending, entry.ping = true, nil;
    local p = st.presence({ from = entry.from; to = entry.to });
    p:tag("x", { xmlns = muc }):tag("history", { maxstanzas = "0" }):up();
    if entry.password then p:text_tag("password", entry.password); end
    module:send(p:reset());
end

local function target(room, item)
    local conf = item and item:get_child("conference", bookmarks);
    local ext = conf and conf:get_child("extensions");
    if not ext or not ext:get_child("stay", ns) then return; end
    local nick = conf:get_child_text("nick");
    if not nick or not nick:match("%S") or not jid.node(room) or jid.resource(room)
        or jid.prep(room) ~= room then return; end
    local to = jid.prep(room.."/"..nick);
    if not to or jid.bare(to) ~= room then return; end
    return to, conf:get_child_text("password");
end

-- Persist only the room ids authorized by the owner. Re-read the private PEP
-- payload on restart, including removals made while this module was disabled.
local function persist(username)
    local saved;
    for room, entry in pairs(accounts[username] or {}) do
        if not entry.blocked then
            saved = saved or {};
            saved[room] = entry.from;
        end
    end
    if not index:set(username, saved) then module:log("error", "Cannot save MUC stay index"); end
end

local function reconcile(username, service, allowed, changed)
    local bare = username.."@"..module.host;
    local configured, config = service:get_node_config(bookmarks, bare);
    if not configured or config.access_model ~= "whitelist" or not config.persist_items
        or config.publish_model ~= "publishers" or not users.user_is_enabled(username, module.host) then
        stop(username, true);
        return;
    end
    local ok, items = service:get_items(bookmarks, bare);
    if not ok then return; end
    local rooms = accounts[username] or {};
    local count = 0;
    for room, entry in pairs(rooms) do
        local to, password = target(room, items[room]);
        if entry.to ~= to or entry.password ~= password then
            rooms[room] = nil;
            leave(entry);
        else
            count = count + 1;
        end
    end
    accounts[username] = rooms;
    for _, room in ipairs(items) do
        if count >= limit then break; end
        if not rooms[room] and (allowed[room] or changed == room) then
            local to, password = target(room, items[room]);
            if to then
                local entry = { from = allowed[room] or (bare.."/muc-stay-"..id.medium()); to = to; password = password };
                rooms[room], resources[entry.from] = entry, entry;
                count = count + 1;
                join(entry);
            end
        end
    end
    if count == 0 then accounts[username] = nil; end
    persist(username);
end

local handlers = {};
local events = { "item-published/"..bookmarks, "item-retracted", "node-deleted", "node-purged" };
module:handle_items("pep-service", function(event)
    local item = event.item;
    local username = jid.node(item.jid);
    local function update(change)
        if change.node ~= bookmarks then return; end
        if not change.item and not change.id then stop(username, true); return; end
        if not accounts[username] and not (change.item and target(change.id, change.item)) then
            return;
        end
        if change.item and (type(change.actor) ~= "string" or jid.bare(change.actor) ~= item.jid) then
            -- Never authorize a join or a credential change from another publisher.
            local rooms = accounts[username];
            if rooms and rooms[change.id] then
                leave(rooms[change.id]);
                rooms[change.id] = nil;
            end
            local saved = index:get(username) or {};
            saved[change.id] = nil;
            index:set(username, saved);
            return;
        end
        reconcile(username, item.service, {}, change.item and change.id);
    end
    handlers[item] = update;
    for _, name in ipairs(events) do module:hook_object_event(item.service.events, name, update); end
end, function(event)
    local item = event.item;
    for _, name in ipairs(events) do module:unhook_object_event(item.service.events, name, handlers[item]); end
    handlers[item] = nil;
end);

module:hook("pre-resource-bind", function(event)
    if event.resource and event.resource:match("^muc%-stay%-") then return false; end
end);
module:hook("message/full", function(event)
    -- Do not let a second copy fall through to bare-JID/offline delivery.
    if resources[event.stanza.attr.to] then return true; end
end, 100);
module:hook("presence/full", function(event)
    local p = event.stanza;
    local entry = resources[p.attr.to];
    if not entry then return; end
    if p.attr.from == entry.to then
        local x = p:get_child("x", muc.."#user");
        if p.attr.type == "error" or p.attr.type == "unavailable" then
            -- Respect removals, bans, nick conflicts and destroyed rooms.
            local _, condition = p:get_error();
            if p.attr.type == "error" and (condition == "remote-server-timeout"
                or condition == "remote-server-not-found" or condition == "service-unavailable") then
                entry.pending = true;
            elseif not entry.leaving then
                entry.blocked = true;
                persist(jid.node(entry.from));
            end
        elseif x and x:get_child_with_attr("status", muc.."#user", "code", "110") then
            entry.pending, entry.ping = nil, nil;
        end
    end
    return true;
end, 100);
module:hook("iq/full", function(event)
    local iq = event.stanza;
    local entry = resources[iq.attr.to];
    if not entry then return; end
    if iq.attr.type == "get" or iq.attr.type == "set" then
        if iq.attr.type == "get" and iq:get_child("ping", "urn:xmpp:ping") then
            module:send(st.reply(iq));
        else
            module:send(st.error_reply(iq, "cancel", "service-unavailable"));
        end
    elseif iq.attr.id == entry.ping and iq.attr.from == entry.to then
        entry.ping = nil;
        if iq.attr.type == "error" and select(2, iq:get_error()) == "not-acceptable" and not entry.blocked then
            join(entry);
        end
    end
    return true;
end, 100);

module:add_timer(interval, function()
    for _, entry in pairs(resources) do
        if not entry.blocked then
            if entry.pending then
                join(entry);
            else
                entry.ping = id.medium();
                module:send(st.iq({ type = "get"; from = entry.from; to = entry.to; id = entry.ping })
                    :tag("ping", { xmlns = "urn:xmpp:ping" }));
            end
        end
    end
    return interval;
end);
module:add_timer(1, function()
    for username in index:users() do
        local saved = index:get(username);
        if saved and not accounts[username] then
            reconcile(username, pep.get_pep_service(username), saved);
        end
    end
end);
local function removed(event)
    if event.host == module.host then stop(event.username, true); end
end
module:hook_global("server-stopping", function()
    for username in pairs(accounts) do stop(username); end
end);
module:hook_global("user-deleted", removed, 100);
module:hook_global("user-disabled", removed, 100);
function module.unload()
    for username in pairs(accounts) do stop(username); end
end
