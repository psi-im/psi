# SPDX-License-Identifier: GPL-2.0-or-later
import numpy as np
import array, os, subprocess as sp, sys, threading, time, wave

for i in (1, 2):
    with wave.open(f'chat{i}.wav') as f:
        assert f.getparams()[:3] == (1, 2, 44100)
        raw = f.readframes(f.getnframes())
        open(f'chat{i}.raw', 'wb').write(raw)
        print('Source offset', i, next(j for j,x in enumerate(array.array('h',raw)) if abs(x)>100)*1000/44100)

events = []
def observe():
    for line in observer.stdout:
        t, kind, *extra = line.split()
        events.append((int(t), kind, *extra))

def monitor():
    while True:
        b = os.read(rec.stdout.fileno(), 65536)
        t = time.monotonic_ns()
        if not b: break
        events.append((t, 'PCM', b))

# Locate the actual onset by matching the first 100 ms of the sound.
src = np.fromfile('chat1.raw', dtype='<i2').astype(float)
offset = np.flatnonzero(abs(src)>100)[0]
template = src[offset:offset+4410]

def match(segment):
    pieces = []
    for t, _, *args in segment:
        if pw:
            b = args[0]
        else:
            pos,n = map(int,args)
            capture.seek(pos)
            b = capture.read(n)
        pieces.append(np.frombuffer(b,dtype='<i2'))
    if not pieces: return None,0,None
    samples = np.concatenate(pieces).astype(float)
    if len(samples)<len(template): return None,0,None
    idx = np.correlate(samples,template,mode='valid').argmax()
    score = np.corrcoef(samples[idx:idx+len(template)],template)[0,1]
    raw = np.flatnonzero(abs(samples)>100)
    early = idx-raw[0] if len(raw) else None
    k = np.searchsorted(np.cumsum([len(a) for a in pieces]),idx,side='right')
    return segment[k][0],round(score,4),early

pw = sys.argv[1] == 'pipewire'
observer = sp.Popen(['./observe'] + ([] if pw else ['record']), stdout=sp.PIPE, text=True)
threading.Thread(target=observe,daemon=True).start()
if pw:
    rec = sp.Popen(['stdbuf','-o0','pw-cat','--record','--target','bench','--properties',
                    '{ stream.capture.sink = true node.passive = true }',
                    '--latency','128','--rate','44100','--channels','1','--format','s16','-'],stdout=sp.PIPE)
    threading.Thread(target=monitor,daemon=True).start()

errors = []
if not pw: capture = open("capture.raw","a+b", buffering=0)
for mode in ('effect','player','sink','preroll'):
    time.sleep(7)
    print("PRE",mode,[e[:2] for e in events[-3:]])
    assert observer.poll() is None and (not pw or rec.poll() is None)
    calls = []
    p = sp.Popen(['./sound',mode], stdout=sp.PIPE,text=True)
    for line in p.stdout:
        t, k, _ = map(int,line.split())
        calls.append(t)
    assert p.wait()==0 and len(calls)==8
    for k,t in enumerate(calls):
        before = [e[1] for e in events if e[0]<t and e[1]!='PCM']
        prev = before[-1] if before else '?'
        segment = sorted(e for e in events if t<=e[0]<t+1500000000)
        trans = [(round((e[0]-t)/1e6,2),e[1]) for e in segment if e[1]!='PCM']
        pcm = [e for e in segment if e[1]=='PCM']
        start = next((e[0] for e in segment if e[1]=='RUNNING'),None)
        first,score,early = match(pcm)
        if not first or score<0.85 or (prev!='RUNNING' and not start):
            errors.append((mode,k))
        print('MEASURE',mode,k,prev,trans,'signal',round((first-t)/1e6,2) if first else None,
              'delta',round((first-start)/1e6,2) if first and start else None,
              'score',score,'earlySamples',early)
observer.terminate()
if pw: rec.terminate()
assert not errors, errors
