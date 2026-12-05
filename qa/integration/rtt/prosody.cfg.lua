-- Ephemeral loopback-only test server; Docker maps ports to 127.0.0.1.
daemonize = false
data_path = "/var/lib/prosody"
pidfile = "/var/lib/prosody/prosody.pid"
authentication = "internal_hashed"
storage = "internal"
allow_registration = false
c2s_interfaces = { "0.0.0.0" }
c2s_ports = { 5222 }
c2s_require_encryption = false
allow_unencrypted_plain_auth = true
http_interfaces = { "0.0.0.0" }
http_ports = { 5280 }
https_ports = { }
consider_websocket_secure = true
modules_enabled = { "roster"; "saslauth"; "disco"; "ping"; "websocket"; }
modules_disabled = { "tls"; "s2s"; }
log = { info = "*console"; }
VirtualHost "localhost"
