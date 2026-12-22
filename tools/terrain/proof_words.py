"""proof_words.py [terrain.exe]: the list of `terrain words` against the program: every word is known to a step, and the corner map is made with each word at its lowest and at its highest (exit 0, or 1 only when the map's own
checks say why); a word nobody knows must be named."""
import json,os,shutil,subprocess,sys
sys.stdout.reconfigure(errors="replace"); H=os.path.dirname(os.path.abspath(__file__)); X=sys.argv[1] if len(sys.argv)>1 else os.path.join(H,"build","terrain.exe"); S=os.path.join(H,"settings","corner.json"); bad=0
W=json.loads(subprocess.run([X,"words"],capture_output=True,text=True,check=True).stdout)["words"]
shutil.rmtree(os.path.join(H,"out","proof_words"),ignore_errors=True)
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
for t in ('rivers.steps=[0]','seed=-1','pictures.width=-5','game.masks=100000','shape.levels=[[900,200,30,0,20,0]]','layers.fine_thick=0','ground.stream_share=2','rivers.steps=[]','rivers.cells=[0]','area.x1=0','area.cell=0','fair.let=10','shape.sea=[]','shape.islands=[[1,2,3,4,5]]','shape.islands=[[1,2,3,4]]','game.plants={"tree":{"brightness":9}}','game.plants={"tree":{"color":[1,2]}}','game.plants={"wall":{}}','game.rock_from_the_side=[9]','ground.patches=-1','coast.cliffs=2','game.cells=4096','around={"x1":1024}'):    # nonsense must be refused in words, at once
    n,v=t.split("=",1); c,o=run([(n,json.loads(v))]); say(c==1 and "terrain:" in o,"%s is refused: %s"%(t,o[o.find("terrain:"):].strip()[:150]))
c,o=run([("game.plants",{"tree":{"brightness":1.3,"also":[.4,.4,.2],"also_share":.3},"bush":{"color":[.3,.4,.2],"strength":.5}}),("game.rock_from_the_side",[0,1]),("shape.islands",[[100,100,160,100,130,150]])]); say(c==0 and "nobody knows" not in o,"colours of plants, rock from the side and an island are taken: exit %d"%c)
F=[("fair.on",True)]
c,o=run(F+[("coast.cliffs",1),("coast.cliffs_reach",30),("ground.patches",1)]); say(c==0 and "nobody knows" not in o,"cliffs far back on a fair map: exit %d, %s"%(c,next((l.strip()[:150] for l in o.split("\n") if "both sides" in l),"nothing said")))
c,o=run(F); say(c==0 and "both sides: at the ends" in o,"a fair map has no fault: %s"%next((l for l in o.split("\n") if "both sides" in l),"nothing said"))
for k,t in(("sides","heights of the land differ from the other side"),("file","heights in the file differ from the other side"),("kept","points of the map not as asked")):
    c,o=run(F+[("game.planted_fault",k)]); l=next((l for l in o.split("\n") if t in l),""); say(c==1 and l!="" and ", 0 of " not in l,"planted fault '%s' is found: %s"%(k,l.strip()[:170]))
c,o=run([("shape.levels",[[800,150,20,46,34,10],[806,150,40,46,34,10]])]); l=next((l for l in o.split("\n") if "want the same ground" in l),""); say(c==1 and l!="","level ground asked for at 20 and at 40: %s"%l[:170])
for t in ('pictures.views={"../../x":[1,2,3,4,5]}','pictures.views={"a b":[1,2,3,4,5]}','pictures.views={"x":[1,2]}','pictures.views={"plan":[1,2,3,4,5]}','pictures.views={"PLAN":[1,2,3,4,5]}','pictures.views={"a":[1,2,3,4,5],"A":[1,2,3,4,5]}','streams.narrowest=1e6','coast.round=1e9','game.rock_from_the_side=[12]','game.planted_fault="x"','game.x0=640.25','streams.textures="/maps/a\', x = os.exit(), y = \'"','streams.textures="/maps/../x"','game.mud="a\\"b"','scenery.models="x/y"','game.name="../x"','game.cells=300','game.starts=[]','game.starts=[[0,0]]','game.mass=[[5000,150]]','moving_water.steps=1e8',
          'gravity.rounds=1e7','moving_water.storms=1000','rivers.creep=1e6','streams.from=0','scenery.around.reach=-400','rivers.top=1e300','rivers.steps=[1e6]'):
    n,v=t.split("=",1); c,o=run([(n,json.loads(v))]); say(c==1 and "terrain:" in o and "progress" not in o,"%s is refused at the start: %s"%(t,o[o.find("terrain:"):].strip()[:150]))
for w in W:
    for v in ([False] if w["kind"]=="switch" else [w["lowest"],w["highest"]]):
        c,o=run([(w["name"],v)]+(F if v==w["highest"] else [])); say(c==0 or (c==1 and "terrain:" not in o and "nobody knows" not in o and "other side" not in o and "same ground" not in o),"%s = %s: exit %d%s"%(w["name"],v,c,"" if c==0 else ", "+" / ".join(l for l in o.split("\n") if "fault" in l)[:160]))
sys.exit(bad>0)
