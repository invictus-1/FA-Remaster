"""proof_words.py [terrain.exe]: the list of `terrain words` against the program: every word is known to a step, and the corner map is made with each word at its lowest and at its highest (exit 0, or 1 only when the map's own
checks say why); a word nobody knows must be named."""
import json,os,subprocess,sys
H=os.path.dirname(os.path.abspath(__file__)); X=sys.argv[1] if len(sys.argv)>1 else os.path.join(H,"build","terrain.exe"); S=os.path.join(H,"settings","corner.json"); bad=0
W=json.loads(subprocess.run([X,"words"],capture_output=True,text=True,check=True).stdout)["words"]
def run(sets,*more):
    a=[X,"run",S,"--cpu","--threads","4","--out",os.path.join(H,"out","proof_words")]+([] if any(n.startswith("pictures") for n,v in sets) else ["--set","pictures={}"])
    if not any(n.startswith("moving_water") for n,v in sets): a+=["--set","moving_water.steps=60"]+(["--set","rivers.steps=[40,14,7,4]"] if not any(n.startswith("rivers") for n,v in sets) else [])    # (less rain, only to be quicker)
    for n,v in sets: a+=["--set",n+"="+json.dumps(v)]
    r=subprocess.run(a+list(more),capture_output=True,text=True); return r.returncode,r.stdout+r.stderr
def say(ok,t):
    global bad; bad+=not ok; print("ok   " if ok else "FAIL ",t,flush=True)
c,o=run([(w["name"],True if w["kind"]=="switch" else w["default"] if w["default"] or w["lowest"]==0 else w["lowest"]) for w in W]); say("nobody knows" not in o and c in(0,1) and "terrain:" not in o,"all %d words are known"%len(W)+("" if "nobody knows" not in o else ": "+o[o.index("settings: nobody"):][:300]))
c,o=run([("rivers.topp",3)]); say(c==1 and '"rivers.topp"' in o and "progress" not in o,"a wrong word is named at once")
c,o=run([("coast.storms",3)]); say(c==1 and '"coast.storms"' in o,"a word in the wrong part is named at the end")
for n in ("rivers","gravity","gravity_after","layers","crags","moving_water","coast","streams","scenery"):
    c,o=run([(n+".on",False)]); say(c==0 or (n in("rivers","coast") and c==1 and "nobody knows" not in o and ("terrain:" not in o or "check found" in o)),"%s switched off: exit %d%s"%(n,c,"" if c==0 else ", "+" / ".join(l for l in o.split("\n") if "FAULT" in l or "nobody" in l or "terrain:" in l)[:200]))
def print_of(): return json.load(open(os.path.join(H,"out","proof_words","run.json"),encoding="utf-8"))["fingerprint"]
c,o=run([]); p=print_of(); d,o=run([("fair.on",False)]); q=print_of(); say(c==0 and d==0 and p==q,"fair switched off is the same land as without fair (%s, %s)"%(p,q))
for t in ('rivers.steps=[0]','seed=-1','pictures.width=-5','game.masks=100000','shape.levels=[[900,200,30,0,20,0]]','layers.fine_thick=0','ground.stream_share=2','rivers.steps=[]','rivers.cells=[0]','area.x1=0','area.cell=0','fair.let=10','shape.sea=[]','game.cells=4096','around={"x1":1024}'):    # nonsense must be refused in words, at once
    n,v=t.split("=",1); c,o=run([(n,json.loads(v))]); say(c==1 and "terrain:" in o,"%s is refused: %s"%(t,o[o.find("terrain:"):].strip()[:150]))
for w in W:
    for v in ([False] if w["kind"]=="switch" else [w["lowest"],w["highest"]]):
        c,o=run([(w["name"],v)]); say(c==0 or (c==1 and "terrain:" not in o and "nobody knows" not in o and "other side" not in o),"%s = %s: exit %d%s"%(w["name"],v,c,"" if c==0 else ", "+" / ".join(l for l in o.split("\n") if "fault" in l)[:160]))
sys.exit(bad>0)
