// SPDX-License-Identifier: GPL-2.0-or-later
// Independent, logged-in StanzaJS peer for the isolated loopback Prosody server.
const http = require('node:http');
const { createClient, RTT } = require('stanza');
const state = { schema: 'psi-rtt-live-v1', connected: false, jid: '', messages: [], drafts: [], receipts: [], display: '', errors: [] };
const input = new RTT.InputBuffer(undefined, true);
const display = new RTT.DisplayBuffer(value => { state.display = value.text; }, true);
const peer = createClient({ jid: 'stanza@localhost', resource: 'stanza', password: 'rtt-local-only',
    transports: { websocket: 'ws://127.0.0.1:55280/xmpp-websocket' }, allowResumption: false });
peer.disco.addFeature('urn:xmpp:rtt:0');
peer.on('session:started', () => {
    state.connected = true; state.jid = peer.jid;
    peer.updateCaps(); peer.sendPresence();
    console.log(JSON.stringify({ event: 'connected', jid: state.jid }));
});
peer.on('disconnected', () => { state.connected = false; });
peer.on('auth:failed', () => { state.errors.push('Authentication failed'); });
peer.on('message', message => {
    if (message.type === 'error') { state.errors.push({ from: message.from, error: message.error }); return; }
    state.nativePeer = message.from;
    if (message.receipt?.type === 'received') state.receipts.push(message.receipt.id);
    if (message.rtt) { state.drafts.push({ from: message.from, rtt: message.rtt }); display.process(message.rtt); }
    if (message.body !== undefined) {
        state.messages.push({ from: message.from, body: message.body }); display.commit();
    }
});
function send(rtt, to) { if (rtt) peer.sendMessage({ to, type: 'chat', rtt }); }
http.createServer(async (req, res) => {
    try {
        if (req.method === 'POST') {
            let body = ''; for await (const part of req) body += part;
            const command = JSON.parse(body || '{}');
            const to = command.to || 'psi@localhost';
            switch (command.op) {
            case 'start': send(input.start(), to); break;
            case 'draft': input.update(command.text); send(input.diff(), to); break;
            case 'commit': peer.sendMessage({ to, type: 'chat', body: command.text }); input.commit(); break;
            case 'mixed': peer.sendMessage({ to, type: 'chat', id: command.id, body: command.body,
                subject: command.subject, rtt: command.rtt, receipt: { type: 'request' } }); break;
            case 'cancel': send(input.stop(), to); break;
            case 'rtt': send(command.rtt, to); break;
            case 'subscribe': peer.sendPresence({ to: 'psi@localhost', type: 'subscribe' }); break;
            case 'presence': peer.sendPresence(); break;
            case 'clear': state.messages.length = 0; state.drafts.length = 0; state.receipts.length = 0; display.commit(); input.commit(); break;
            case 'disco': {
                const info = await peer.getDiscoInfo(to);
                state.features = info.disco?.features || info.features || [];
                break;
            }
            }
        }
        res.writeHead(200, { 'Content-Type': 'application/json' }); res.end(JSON.stringify(state));
    } catch (error) { res.writeHead(500); res.end(JSON.stringify({ error: error.message })); }
}).listen(55381, '127.0.0.1', () => console.log('Control endpoint: http://127.0.0.1:55381'));
peer.connect();
for (const signal of ['SIGINT', 'SIGTERM']) process.on(signal, () => { peer.disconnect(); process.exit(0); });
