import array,os,sys,time,re,subprocess as sp,threading,wave,statistics
def cmd(*args):
    return sp.check_output(args,text=True).strip()
origin=[]
for i in (1,2):
    path=f'chat{i}'
    with wave.open(path+'.wav') as f:
        assert f.getparams()[:3]==(1,2,44100)
        raw=f.readframes(f.getnframes())
        open(path+'.raw','wb').write(raw)
        origin.append(next(j for j,x in enumerate(array.array('h',raw)) if abs(x)>100)*1000/44100)
print('source offsets ms',origin)
def state():
    return (cmd('pactl','list','short','sinks').splitlines()[0].split()[-1],cmd('pactl','list','short','sink-inputs').splitlines())
def run(mode,phase):
    data=[];events=[];calls=[];snap=[]
    def monitor():
        while True:
            b=os.read(rec.stdout.fileno(),16384)
            t=time.monotonic_ns()
            if not b:break
            data.append((t,b))
    def subscribe():
        for l in sub.stdout:
            if 'sink-input' in l and 'change' not in l:
                events.append((time.monotonic_ns(),l.strip()))
    sub=sp.Popen(['stdbuf','-oL','pactl','subscribe'],stdout=sp.PIPE,text=True)
    st=threading.Thread(target=subscribe);st.start()
    if phase=='timing':
        rec=sp.Popen(['parec','--device=bench.monitor','--rate=44100','--channels=1','--format=s16le','--latency-msec=10','--raw'],stdout=sp.PIPE)
        rt=threading.Thread(target=monitor);rt.start()
    if phase=='timing':
        sp.run(['paplay','chat2.wav'],check=True)
    time.sleep(.7)
    p=sp.Popen(['./sound',mode,phase],stdout=sp.PIPE,text=True)
    for line in p.stdout:
        t,k,i=map(int,line.split());calls.append((t,i))
        if phase=='idle':
            time.sleep(.3);snap.append(('playing'+str(k),state()))
            if k==3:
                time.sleep(6.6);snap.append(('gap',state()))
    assert p.wait()==0 and len(calls)==(10 if phase=='timing' else 5)
    time.sleep(.25)
    if phase=='timing':
        rec.terminate();rt.join();rec.wait()
    sub.terminate();st.join();sub.wait()
    starts=[round((t-calls[0][0])/1e6) for t,l in events if 'new' in l]
    stops=[round((t-calls[0][0])/1e6) for t,l in events if 'remove' in l]
    print('RESULT',mode,phase,'opens',len(starts),starts,'closes',stops,'snap',[(label,x,[l.split()[0] for l in y]) for label,(x,y) in snap])
    if phase!='timing':return
    latency=[];counts=[]
    for t,i in calls:
        times=[]
        for chunk,b in data:
            if t<=chunk<t+1400000000:
                a=array.array('h',b)
                ids=[j for j,v in enumerate(a) if abs(v)>100]
                if ids:times.append(((chunk-t)/1e6,len(ids)))
        latency.append(round(times[0][0],1) if times else None)
        counts.append(sum(v for _,v in times))
    print('ARRIVAL',mode,'latency',latency,'sample_counts',counts,'chunks',len(data))
for phase in ('idle','timing'):
    for mode in ('effect','player','sink'):
        run(mode,phase)
