"""proof_words.py [terrain.exe]: the list of `terrain words` against the program: every word is known to a step, and the corner map is made with each word at its lowest and at its highest (exit 0, or 1 only when the map's own
checks say why); a word nobody knows must be named."""
import json,os,subprocess,sys
H=os.path.dirname(os.path.abspath(__file__)); X=sys.argv[1] if len(sys.argv)>1 else os.path.join(H,"build","terrain.exe"); S=os.path.join(H,"settings","corner.json"); bad=0
W=json.loads(subprocess.run([X,"words"],capture_output=True,text=True,check=True).stdout)["words"]
def run(sets,*more):
    a=[X,"run",S,"--cpu","--threads","4","--out",os.path.join(H,"out","proof_words"),"--set","pictures={}"]
    for n,v in sets: a+=["--set",n+"="+json.dumps(v)]
    r=subprocess.run(a+list(more),capture_output=True,text=True); return r.returncode,r.stdout+r.stderr
def say(ok,t):
    global bad; bad+=not ok; print("ok   " if ok else "FAIL ",t,flush=True)
c,o=run([(w["name"],True if w["kind"]=="switch" else w["default"] if w["default"] or w["lowest"]==0 else w["lowest"]) for w in W]); say("nobody knows" not in o and c in(0,1) and "terrain:" not in o,"all %d words are known"%len(W)+("" if "nobody knows" not in o else ": "+o[o.index("settings: nobody"):][:300]))
c,o=run([("rivers.topp",3)]); say(c==1 and "rivers.topp" in o,"a wrong word is named")
for w in W:
    for v in ([False] if w["kind"]=="switch" else [w["lowest"],w["highest"]]):
        c,o=run([(w["name"],v)]); say(c==0 or (c==1 and "terrain:" not in o and "nobody knows" not in o),"%s = %s: exit %d%s"%(w["name"],v,c,"" if c==0 else ", "+" / ".join(l for l in o.split("\n") if "fault" in l)[:160]))
sys.exit(bad>0)
