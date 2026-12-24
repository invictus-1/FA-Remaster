"""proof_odd.py [terrain.exe]: odd input. Settings that are broken, of the wrong kind, very large or saved by another editor; folders that cannot be written; too little memory. Each is refused with a last line that says why and leaves
neither a map nor a run.json, or makes a sound map. --random n [first seed]: n plans with every word at random within its limits (coarse, seconds each), looked over for numbers that are none."""
import array,concurrent.futures as cf,itertools,json,math,os,random,re,subprocess,sys,time
sys.stdout.reconfigure(errors="replace"); H=os.path.dirname(os.path.abspath(__file__)); V=[a for a in sys.argv[1:] if a.endswith(".exe")]; X=os.path.abspath(V[0]) if V else os.path.join(H,"build","terrain.exe"); S=os.path.join(H,"settings","corner.json")
O=os.path.join(H,"out","proof_odd_"+time.strftime("%Y%m%d_%H%M%S")); os.makedirs(O); TEXT=open(S,encoding="utf-8").read(); FAST=["--cpu","--threads","3","--set","moving_water.steps=60","--set","rivers.steps=[40,14,7,4]"]; bad=0; N=itertools.count(1)
def go(args,out,limit=0):
    a=[X,*args,"--out",out]; k={}
    if limit:    # (a job of Windows' with that much memory at most)
        import ctypes as C, ctypes.wintypes as W
        class B(C.Structure): _fields_=[("a",C.c_int64*2),("flags",W.DWORD),("b",C.c_size_t*2),("c",W.DWORD),("d",C.c_size_t),("e",W.DWORD*2)]
        class E(C.Structure): _fields_=[("basic",B),("io",C.c_uint64*6),("process",C.c_size_t),("job",C.c_size_t),("peak",C.c_size_t*2)]
        K=C.windll.kernel32; K.CreateJobObjectW.restype=C.c_void_p; j=K.CreateJobObjectW(None,None); e=E(); e.basic.flags=0x100; e.process=limit; assert K.SetInformationJobObject(C.c_void_p(j),9,C.byref(e),C.sizeof(e))
        p=subprocess.Popen(a,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,creationflags=4); assert K.AssignProcessToJobObject(C.c_void_p(j),C.c_void_p(int(p._handle))); C.windll.ntdll.NtResumeProcess(C.c_void_p(int(p._handle)))
        o=p.communicate()[0]; return p.returncode,o.decode("utf-8","replace")
    r=subprocess.run(a,capture_output=True); return r.returncode,(r.stdout+r.stderr).decode("utf-8","replace")
def last(o): return ([l for l in o.replace("\r","").split("\n") if l.strip()] or ["(nothing said)"])[-1].strip()
def map_in(out): m=os.path.join(out,"maps"); return sorted(os.listdir(m)) if os.path.isdir(m) else []
def say(ok,t):
    global bad; bad+=not ok; print("ok   " if ok else "FAIL ",t,flush=True)
def refused(what,args,limit=0,out=None):
    n=next(N); d=out or os.path.join(O,"r%d"%n); c,o=go(args,d,limit); l=last(o); good=c in(1,2) and (l.startswith("terrain:") or c==2) and not map_in(d) and not os.path.exists(os.path.join(d,"run.json"))
    return good,"%s: exit %d, %s%s"%(what,c,l[:170],"" if good else "; map %s, run.json %s"%(map_in(d),os.path.exists(os.path.join(d,"run.json"))))
def made(what,args,names=("TX_CORNER",)):
    n=next(N); d=os.path.join(O,"m%d"%n); c,o=go(args,d); good=c==0 and map_in(d)==list(names) and os.path.exists(os.path.join(d,"run.json")); return good,"%s: exit %d, %s"%(what,c,last(o)[:170])
def either(what,args,limit):    # (too little memory, wherever it runs out: a sound map or a clear word, nothing between)
    g,t=refused(what,args,limit)
    if g: return "memory" in t,t
    d=os.path.join(O,"r"+what.split()[0]); c,o=go(args,d,limit); return (c==0 and map_in(d)==["TX_CORNER"]) or (c==1 and "not enough memory" in last(o) and not map_in(d)),"%s: exit %d, %s"%(what,c,last(o)[:170])
def file(name,data): p=os.path.join(O,name); open(p,"wb").write(data if isinstance(data,bytes) else data.encode("utf-8")); return p
def one(*sets): return ["run",S,*FAST,*[v for s in sets for v in("--set",s)]]
def without(*parts): j=json.loads(re.sub(r"//.*","",TEXT)); [j.pop(p) for p in parts]; return j
if "--random" not in sys.argv:
    J=[(refused,"no such file",["run",os.path.join(O,"nothing.json")]),(refused,"a folder for the settings",["run",O]),(refused,"an empty file",["run",file("empty.json","")]),(refused,"only spaces",["run",file("spaces.json","  \n ")]),(refused,"half a file",["run",file("half.json",TEXT[:len(TEXT)//2])]),
       (refused,"UTF-16",["run",file("utf16.json",TEXT.encode("utf-16"))]),(refused,"zeros",["run",file("zeros.json",bytes(3000))]),(refused,"a list for the whole",["run",file("list.json","[1,2]")]),(refused,"a number for the whole",["run",file("number.json","5")]),(refused,"nothing in it",["run",file("none.json","{}")]),
       (refused,"another version",one("version=99")),(refused,"threads are a word",[*one(),"--threads","many"]),(refused,"0 threads",[*one(),"--threads","0"]),(refused,"--set without a name",one("=5")),(refused,"--set with an empty part",one("rivers..top=5")),(refused,"--set without a value",one("rivers.top=")),
       (refused,"a word of the wrong kind",one('rivers.top="high"')),(refused,"0 x",one("rivers.top=0x10")),(refused,"scenery_lod 9",one("game.scenery_lod=9")),(refused,"a half seed",one("seed=1.5")),(refused,"a map called NUL",one('game.name="NUL"')),(refused,"a map called com1",one('game.name="com1"')),(refused,"a view called aux",one('pictures.views={"aux":[930,90,420,24,40]}')),
       (refused,"land far from the middle",one("area.x0=1e8","area.x1=1.00000512e8")),(refused,"water in the sky",one("water=1e6")),(refused,"mountains higher than a map holds",one("rivers.top=5000")),(refused,"water higher than a map holds",one("water=600")),*[(either,"%d MB of memory"%m,one(),m<<20) for m in(60,120,170,220,270,320,370)]]
    J+=[(refused,"%s is %s"%(p,v),one("%s=%s"%(p,v))) for p in("area","shape","shape.edge","rivers","gravity","gravity_after","layers","crags","moving_water","moving_water.between","coast","streams","ground","scenery","scenery.woods","scenery.cliffs","scenery.rockfall","scenery.stones","game","game.plants","around","scenery.around","fair","pictures","pictures.views") for v in("false","7",'"x"')]
    J+=[(refused,"%s is a part"%p,one(p+'={"a":1}')) for p in("shape.sea","shape.ridges","shape.valleys","shape.ways","shape.levels","shape.open","shape.islands","layers.beds","layers.faults","game.starts","game.mass","game.hydrocarbon","game.rock_from_the_side","rivers.cells","rivers.steps")]
    J+=[(made,"saved with a mark in front (UTF-8)",["run",file("bom.json",b"\xef\xbb\xbf"+TEXT.encode()),*FAST]),(made,"Windows' line ends",["run",file("crlf.json",TEXT.replace("\r","").replace("\n","\r\n").encode()),*FAST]),(made,"seed 0",one("seed=0","game.scenery_lod=1")),(made,"the largest seed",one("seed=4294967295")),(made,"1 thread",[*one(),"--threads","1"]),(made,"1000 threads",[*one(),"--threads","1000"]),
        (made,"no pictures",["run",file("nopic.json",json.dumps(without("pictures"))),*FAST]),(made,"land below nought",one("area.x0=640","shape.low=2","coast.on=false")),(made,"a name of 40",one('game.name="%s"'%("A"*40)),("A"*40,))]
    with cf.ThreadPoolExecutor(4) as ex:
        for f in[ex.submit(j[0],*j[1:]) for j in J]: say(*f.result())
    d=os.path.join(O,"file"); file("file","x"); c,o=go(one(),d); say(c==1 and last(o).startswith("terrain:"),"the folder's name is a file's: %s"%last(o))
    d=os.path.join(O,"closed"); os.makedirs(d); me="*S-1-1-0"; subprocess.run(["icacls",d,"/deny",me+":(OI)(CI)(WD,AD)"],capture_output=True); say(*refused("a folder without the right to write",one(),0,d)); subprocess.run(["icacls",d,"/remove:d",me],capture_output=True)
    d=os.path.join(O,"held"); c,o=go(one(),d); a=json.load(open(os.path.join(d,"run.json")))["fingerprint"]; hold=open(os.path.join(d,"plan.png"),"rb"); c,o=go(one("seed=9"),d); hold.close(); say(c==1 and "plan.png" in o,"a picture open in another program: exit %d, %s"%(c,last(o)))
    d=os.path.join(O,"stopped"); go(one(),d); p=subprocess.Popen([X,*one("seed=9"),"--out",d],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
    for l in p.stdout:
        if l.startswith("water") and "heights" in l: break
    p.kill(); p.communicate(); say(not os.path.exists(os.path.join(d,"run.json")) and map_in(d)==["TX_CORNER"],"stopped half way: no run.json of the run before beside new pictures, the old map is there"); c,o=go(one(),d); say(c==0 and os.path.exists(os.path.join(d,"run.json")) and not os.path.exists(os.path.join(d,".making")),"and started again: exit %d, %s"%(c,last(o)))
    d=os.path.join(O,"late"); go(one(),d); a=open(os.path.join(d,"run.json"),"rb").read(); c,o=go(one("pictures.width=5"),d); say(c==1 and "width" in last(o) and open(os.path.join(d,"run.json"),"rb").read()==a and not os.path.exists(os.path.join(d,".making")),"a wrong size of the pictures: refused before anything is made (%s)"%last(o))
    v=os.path.join(O,"victim","deep"); os.makedirs(v); open(os.path.join(v,"keep.txt"),"w").write("keep"); h=os.path.join(O,"linked",".making","TX_CORNER"); os.makedirs(h)
    if os.name=="nt": import _winapi; _winapi.CreateJunction(os.path.dirname(v),os.path.join(h,"link"))
    else: os.symlink(os.path.dirname(v),os.path.join(h,"link"))
    d=os.path.join(O,"linked"); c,o=go(one(),d); say(c==0 and map_in(d)==["TX_CORNER"] and os.path.exists(os.path.join(v,"keep.txt")),"a half made map with a link in it: nothing behind the link is deleted, exit %d"%c)
    d=os.path.join(O,"deep"+"/x"*3+"/"+"y"*200); c,o=go(one(),d); say((c==0 and map_in(d)==["TX_CORNER"]) or (c==1 and last(o).startswith("terrain:")),"a very long path: exit %d, %s"%(c,last(o)[:300]))
else:
    k=sys.argv.index("--random"); count=int(sys.argv[k+1]); first=int(sys.argv[k+2]) if len(sys.argv)>k+2 and sys.argv[k+2].isdigit() else 1; W=json.loads(subprocess.run([X,"words"],capture_output=True,text=True,check=True).stdout)["words"]; full="--maps" in sys.argv
    def dice(s):
        r=random.Random(s); sets=["seed=%d"%r.choice([0,1,2**31-1,2**31,2**32-1,r.randrange(2**32)])]
        for w in W:
            if w["name"].startswith("pictures") or r.random()<0.5 or (full and w["name"]=="moving_water.steps"): continue
            lo,hi=w.get("lowest",0),w.get("highest",1); v=r.random()<0.5 if w["kind"]=="switch" else r.choice([lo,hi,lo+(hi-lo)*r.random(),lo+(hi-lo)*r.random()]); v=v if isinstance(v,bool) else round(v) if w["kind"]=="whole" else round(v,4); sets.append("%s=%s"%(w["name"],json.dumps(v)))
        if r.random()<0.4: sets.append("fair.on=true")
        d=os.path.join(O,"d%d"%s); a=[X,"run",S,"--cpu","--threads","3","--out",d]+(["--set","moving_water.steps=60"] if full else ["--coarse"])+["--set","pictures={}"]+[v for t in sets for v in("--set",t)]; t=time.time(); p=subprocess.run(a,capture_output=True); o=(p.stdout+p.stderr).decode("utf-8","replace"); why=""
        if p.returncode not in(0,1) or (p.returncode==1 and not("terrain:" in o or "faults" in o)): why="exit %d"%p.returncode
        elif "terrain:" in o: why="refused: "+last(o)
        elif "nobody knows" in o: why=last(o)
        else:
            h=array.array("f"); h.frombytes(open(os.path.join(d,"heights.f32"),"rb").read())
            if any(not math.isfinite(x) for x in h): why="heights that are no numbers"
            elif max(h)>512 or min(h)<-200: why="heights %.0f to %.0f"%(min(h),max(h))
        f=[l.strip()[:200] for l in o.split("\n") if "FAULT" in l]
        return s,why,f,time.time()-t,sets
    with cf.ThreadPoolExecutor(4) as ex:
        for s,why,f,took,sets in ex.map(dice,range(first,first+count)):
            if why or f: say(not why,"%d (%.0f s): %s %s\n      %s"%(s,took,why," / ".join(f)," ".join(sets) if why else ""))
print("odd input: %s"%("all as it should be" if not bad else "%d wrong"%bad)); sys.exit(bad>0)
