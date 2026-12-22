"""proof_threads.py [settings.json] [--gpu]: the same settings, made twice with other numbers of threads, must give the same bytes in every file of the output (run.json without its times and its number of threads)."""
import hashlib,json,os,shutil,subprocess,sys
H=os.path.dirname(os.path.abspath(__file__)); X=os.path.join(H,"build","terrain.exe"); a=[v for v in sys.argv[1:] if v!="--gpu"]; S=a[0] if a else os.path.join(H,"settings","corner.json"); O=os.path.join(H,"out","proof_threads"); made=[]
for t in (3,8):
    o="%s_%d"%(O,t); shutil.rmtree(o,ignore_errors=True)
    r=subprocess.run([X,"run",S,"--gpu" if "--gpu" in sys.argv else "--cpu","--threads",str(t),"--out",o],capture_output=True,text=True)
    if r.returncode: sys.exit("FAIL  the run with %d threads: exit %d\n%s"%(t,r.returncode,(r.stdout+r.stderr)[-600:]))
    f={}
    for d,_,n in os.walk(o):
        for k in n:
            p=os.path.join(d,k); b=open(p,"rb").read()
            if k=="run.json": j=json.loads(b); [j.pop(w) for w in("seconds","steps","threads")]; b=json.dumps(j).encode()
            f[os.path.relpath(p,o)]=hashlib.sha256(b).hexdigest()
    made.append(f)
bad=sorted(k for k in set(made[0])|set(made[1]) if made[0].get(k)!=made[1].get(k))
print(("FAIL  differs: "+", ".join(bad)) if bad else "ok    3 and 8 threads: all %d files the same"%len(made[0])); sys.exit(bool(bad))
