// SPDX-License-Identifier: GPL-2.0-or-later
// The peer implementation is the published StanzaJS codec and RTT buffers.
const assert = require('node:assert/strict');
const { spawn } = require('node:child_process');
const readline = require('node:readline');
const { createClient, JXT, RTT } = require('stanza');
const executable = process.argv[2];
if (!executable) throw new Error('Usage: node interop.cjs /path/to/rtt_interop_driver');
const child = spawn(executable, [], { stdio: ['pipe', 'pipe', 'inherit'], windowsHide: true });
const readers = [];
const lines = readline.createInterface({ input: child.stdout });
lines.on('line', line => { const resolve = readers.shift(); if (!resolve) throw new Error('Unexpected driver output'); resolve(JSON.parse(line)); });
let exited = false;
child.on('exit', code => { exited = true; if (readers.length) { console.error('Driver exited:', code); process.exitCode = 1; } });
const command = data => new Promise((resolve, reject) => {
    if (exited) return reject(new Error('Driver exited'));
    const timeout = setTimeout(() => reject(new Error('Driver timeout')), 15000);
    readers.push(reply => { clearTimeout(timeout); assert.equal(reply.error, ''); resolve(reply); });
    child.stdin.write(JSON.stringify(data) + '\n');
});
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
const peer = createClient({ jid: 'bob@example.test/stanza' });
const display = new RTT.DisplayBuffer(undefined, true);
const encode = data => peer.stanzas.export('message', {
    from: 'bob@example.test/stanza', to: 'alice@example.test/psi', type: 'chat', ...data
}).toString();
let checks = 0;
function equal(actual, expected) { assert.equal(actual, expected); ++checks; }
async function consume(response) {
    for (const xml of response.outgoing) {
        const stream = JXT.parse(`<stream xmlns="jabber:client">${xml}</stream>`);
        const stanza = peer.stanzas.import(stream.children[0]);
        equal(stanza.from, 'alice@example.test/psi');
        if (stanza.rtt) display.process(stanza.rtt);
    }
    await sleep(20); // Stanza's independent DisplayBuffer drains asynchronously.
}
(async () => {
    await consume(await command({ op: 'enable', value: true }));
    const drafts = ['A😀B', 'AB', 'A中B', '<>&\ntext', 'e\u0301', ' ', ''];
    for (const text of drafts) {
        await sleep(750);
        await consume(await command({ op: 'compose', text }));
        equal(display.text, text.normalize('NFC'));
    }
    const input = new RTT.InputBuffer(undefined, true);
    let response = await command({ op: 'receive', xml: encode({ rtt: input.start() }) });
    equal(response.sharing, true); // Peer activation does not change local consent.
    for (const text of ['A😀B', 'AB', 'XAB', 'X\n中B', ' ', '']) {
        input.update(text);
        const packet = input.diff(); assert.ok(packet);
        response = await command({ op: 'receive', xml: encode({ rtt: packet }) });
        equal(response.preview, text ? 'bob@example.test/stanza: ' + text : '');
    }
    input.update('committed');
    await command({ op: 'receive', xml: encode({ rtt: input.diff() }) });
    response = await command({ op: 'receive', xml: encode({ body: 'committed' }) });
    equal(response.preview, '');
    response = await command({ op: 'receive', xml: encode({ rtt: input.stop() }) });
    equal(response.sharing, true); // Peer stops only its own stream.
    const timed = { event: 'new', seq: 100, actions: [
        { type: 'insert', text: 'A' }, { type: 'wait', duration: 300 },
        { type: 'insert', text: '😀' }, { type: 'wait', duration: 250 },
        { type: 'insert', text: 'B' }
    ] };
    response = await command({ op: 'receive', xml: encode({ rtt: timed }) });
    equal(response.preview, 'bob@example.test/stanza: A');
    await sleep(350);
    response = await command({ op: 'poll' });
    equal(response.preview, 'bob@example.test/stanza: A😀');
    await sleep(300);
    response = await command({ op: 'poll' });
    equal(response.preview, 'bob@example.test/stanza: A😀B');
    await command({ op: 'receive', xml: encode({ rtt: timed }) });
    response = await command({ op: 'receive', xml: encode({ body: 'authoritative' }) });
    equal(response.preview, '');
    await sleep(650);
    response = await command({ op: 'poll' });
    equal(response.preview, ''); // Pending playback must not resurrect a committed bubble.
    await command({ op: 'encrypted', value: true });
    response = await command({ op: 'enable', value: true });
    equal(response.sharing, true); equal(response.outgoing.length, 0);
    console.log(`PASS: ${checks} StanzaJS 12.22.1 / native ChatWidget + Iris parser interoperability checks`);
    console.log('Transport: two processes, XML over local stdio; no live Psi account or XMPP server.');
})().catch(error => { console.error(error); process.exitCode = 1; }).finally(() => { child.stdin.end(); child.kill(); });
