-- Disposable loopback test server; never use these credentials for real accounts.
admins = {}
interfaces = { "0.0.0.0" }
c2s_ports = { 5222 }
s2s_ports = {}
c2s_require_encryption = false
allow_unencrypted_plain_auth = true
authentication = "internal_hashed"
storage = "internal"
data_path = "/var/lib/prosody"
pidfile = "/tmp/prosody.pid"
plugin_paths = { "/opt/omemo-test" }
modules_enabled = { "roster"; "saslauth"; "disco"; "ping"; "private"; "pep"; "mam"; "omemo_ui_test"; }
modules_disabled = { "tls"; "s2s"; }
default_archive_policy = true
archive_expires_after = "1w"
log = { info = "*console"; error = "*console"; }
-- Use the real XEP-0363 HTTP service. The CI-only CA is trusted by both
-- Psi profiles; TLS checks must stay enabled.
http_ports = {}
https_ports = { 5281 }
https_interfaces = { "0.0.0.0" }
https_ssl = {
    certificate = "/opt/omemo-tls/server.crt";
    key = "/opt/omemo-tls/server.key";
}
VirtualHost "localhost"
Component "upload.localhost" "http_file_share"
    http_host = "localhost"
    http_external_url = "https://localhost:55324/"
