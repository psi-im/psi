# SPDX-License-Identifier: GPL-2.0-or-later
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
        for j, v in enumerate(array.array('h', b)):
            if abs(v)>100:
                events.append((t, 'PCM', j, len(b)//2))
                break

pw = sys.argv[1] == 'pipewire'
observer = sp.Popen(['./observe'] + ([] if pw else ['record']), stdout=sp.PIPE, text=True)
threading.Thread(target=observe,daemon=True).start()
if pw:
    rec = sp.Popen(['stdbuf','-o0','pw-cat','--record','--target','bench','--properties',
                    '{ stream.capture.sink = true node.passive = true }',
                    '--latency','128','--rate','44100','--channels','1','--format','s16','-'],stdout=sp.PIPE)
    threading.Thread(target=monitor,daemon=True).start()

errors = []
for mode in ('effect','player','sink','preroll'):
    time.sleep(7)
    print('PRE',mode,events[-3:])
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
        if not pcm or (prev!='RUNNING' and not start):
            errors.append((mode,k))
        first = pcm[0][0] if pcm else None
        print('MEASURE',mode,k,prev,trans,'signal',round((first-t)/1e6,2) if first else None,
              'delta',round((first-start)/1e6,2) if first and start else None,
              'frame',pcm[0][2:] if pcm else None,'chunks',len(pcm))
observer.terminate()
if pw: rec.terminate()
assert not errors, errors
