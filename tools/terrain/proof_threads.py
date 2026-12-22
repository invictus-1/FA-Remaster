"""proof_threads.py [settings.json] [--gpu]: the same settings, made twice with other numbers of threads, must give the same bytes in every file of the output (run.json without its times and its number of threads).
Without settings: the corner map as it is, and once more as a fair map with land around it. --gpu fails when the card did not do the work."""
import hashlib,json,os,shutil,subprocess,sys
sys.stdout.reconfigure(errors="replace"); H=os.path.dirname(os.path.abspath(__file__)); X=os.path.join(H,"build","terrain.exe"); G="--gpu" in sys.argv; a=[v for v in sys.argv[1:] if v!="--gpu"]; O=os.path.join(H,"out","proof_threads"); C=os.path.join(H,"settings","corner.json"); bad=0
def files(what,S,*more):
    made=[]
    for t in (3,8):
        o="%s_%d"%(O,t); shutil.rmtree(o,ignore_errors=True)
        r=subprocess.run([X,"run",S,"--gpu" if G else "--cpu","--threads",str(t),"--out",o,*more],capture_output=True,text=True)
        if r.returncode: print("FAIL  %s with %d threads: exit %d\n%s"%(what,t,r.returncode,(r.stdout+r.stderr)[-600:])); return 1
        by=json.load(open(os.path.join(o,"run.json"),encoding="utf-8"))["water_and_gravity_by"]
        if G and "processor" in by: print("FAIL  %s: asked for the card, but it was the %s"%(what,by)); return 1
        f={}
        for d,_,n in os.walk(o):
            for k in n:
                p=os.path.join(d,k); b=open(p,"rb").read()
                if k=="run.json": j=json.loads(b); [j.pop(w) for w in("seconds","steps","threads")]; b=json.dumps(j).encode()
                f[os.path.relpath(p,o)]=hashlib.sha256(b).hexdigest()
        made.append(f)
    no=sorted(k for k in set(made[0])|set(made[1]) if made[0].get(k)!=made[1].get(k))
    print("FAIL  %s differs: %s"%(what,", ".join(no)) if no else "ok    %s, 3 and 8 threads, by the %s: all %d files the same"%(what,by,len(made[0])),flush=True); return bool(no)
if a: bad=files(os.path.basename(a[0]),a[0])
else: bad=files("corner",C)|files("corner, fair, with land around",C,"--set","fair.on=true","--set",'around={"x0":-128,"z0":-896,"x1":2048,"z1":1280,"cell":4}',"--set","scenery.around={}")
sys.exit(bad)
