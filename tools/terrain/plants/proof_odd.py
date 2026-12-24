"""proof_odd.py GENERATOR_SRC TEXCONV [node.exe]: odd orders for plant_make.mjs. A wrong one is refused with the reason as the last line and nothing in the folder; a run that fails or is stopped leaves the set that was there bit for bit."""
import concurrent.futures as cf,copy,hashlib,json,os,shutil,struct,subprocess,sys,time
sys.stdout.reconfigure(errors="replace"); H=os.path.dirname(os.path.abspath(__file__)); G,T=[os.path.abspath(a) for a in sys.argv[1:3]]; N=sys.argv[3] if len(sys.argv)>3 else "node"; O=os.path.join(H,"..","out","proof_plants_"+time.strftime("%Y%m%d_%H%M%S")); O=os.path.abspath(O); os.makedirs(O); bad=0
GOOD={"name":"bush_t","species":"Common Hazel","height":.6,"metres":2,"levels":[120,60,30,6],"size":512,"curve":False,"own":True,"virtual":"/maps/x/bush_t","treegen":G,"texconv":T}
def say(ok,t):
    global bad; bad+=not ok; print("ok   " if ok else "FAIL ",t,flush=True)
def go(folder,change={},drop=(),raw=None,where=None):
    d=where or os.path.join(O,folder,"set"); os.makedirs(os.path.join(O,folder),exist_ok=True); o=copy.deepcopy(GOOD); o["out"]=d; o.update(change); [o.pop(k,None) for k in drop]; f=os.path.join(O,folder,"order.json"); open(f,"wb").write(raw if raw is not None else json.dumps(o).encode()); return d,[N,os.path.join(H,"plant_make.mjs"),f]
def run(a): r=subprocess.run(a,capture_output=True); o=(r.stdout+r.stderr).decode("utf-8","replace"); return r.returncode,([l for l in o.replace("\r","").split("\n") if l.strip()] or ["(nothing said)"])[-1].strip(),o
def marks(d): return {os.path.relpath(os.path.join(r,k),d).replace("\\","/"):hashlib.sha256(open(os.path.join(r,k),"rb").read()).hexdigest() for r,_,n in os.walk(d) for k in n}
def whole(d):    # every blueprint's files are there, the pictures packed, nothing half made
    m=marks(d); b=[k for k in m if k.endswith("_prop.bp")]; miss=[]
    for k in b:
        t=open(os.path.join(d,k),encoding="utf-8").read(); import re
        miss+=[f for f in re.findall(r"'([^']+\.(?:scm|dds))'|\"([^\"]+\.(?:scm|dds))\"",t) for f in f if f and os.path.basename(f) not in {os.path.basename(x) for x in m}]
        miss+=["%s_lod%d.scm"%(k[:-8],i) for i in range(4) if "%s_lod%d.scm"%(k[:-8],i) not in m]
    miss+=[k for k in m if k.endswith(".new") or ".making" in k]+[k for k in m if k.endswith(".dds") and open(os.path.join(d,k),"rb").read(88)[84:87]!=b"DXT"]; return len(b),miss
W=[("unknown species",{"species":"No Such Tree"},()),("a species that is a number",{"species":7},()),("one level",{"levels":[300]},()),("no levels",{"levels":[]},()),("five levels",{"levels":[300,100,50,20,6]},()),("a level of nothing",{"levels":[300,100,0,6]},()),("a level that is a word",{"levels":[300,100,"x",6]},()),("levels no list",{"levels":300},()),
   ("no seeds",{"seeds":[]},()),("nine seeds",{"seeds":list(range(9))},()),("a half seed",{"seeds":[1.5]},()),("a word nobody knows",{"hight":2},()),("no name",{},("name",)),("no folder",{},("out",)),("no species",{},("species",)),("a name with a path",{"name":"../x"},()),("a name of Windows'",{"name":"nul"},()),("a name in capitals",{"name":"Tree"},()),("a name of 100",{"name":"a"*100},()),
   ("height 0",{"height":0},()),("height below 0",{"height":-1},()),("height a word",{"height":"2"},()),("metres 0",{"metres":0},()),("a colour of two",{"leaf":[10,20]},()),("a colour over 255",{"bark":[300,1,1]},()),("pictures of 1000",{"size":1000},()),("own is a word",{"own":"yes"},()),("a path out of the game",{"virtual":"/maps/../x"},()),
   ("a group of 0",{"groups":[{"name":"g","count":0,"radius":2}]},()),("a group without a radius",{"groups":[{"name":"g","count":3}]},()),("a group with a path",{"groups":[{"name":"../g","count":3,"radius":2}]},()),("a group called as the plant",{"groups":[{"name":"bush_t","count":3,"radius":2}]},()),("two groups of a name",{"groups":[{"name":"g","count":3,"radius":2}]*2},()),("a group that is a number",{"groups":[5]},()),("a group of 257",{"groups":[{"name":"g","count":257,"radius":90,"apart":.1}]},()),("a group of too many corners",{"levels":[600,60,30,6],"groups":[{"name":"g","count":250,"radius":90,"apart":.1}]},()),
   ("no texconv",{"texconv":os.path.join(O,"none.exe")},()),("texconv that is none",{"texconv":os.path.join(H,"README.md")},()),("texconv that does nothing",{"texconv":os.path.join(os.environ["SystemRoot"],"System32","where.exe")},()),("no generator",{"treegen":O},())]
def held(f,share):   # opened as another program may have it: share 1 reading, 2 writing, 4 taking away
    h=K.CreateFileW(f,0x80000000,share,None,3,0,None); assert h not in(None,2**64-1),f; return ctypes.c_void_p(h)
import ctypes; K=ctypes.windll.kernel32; K.CreateFileW.restype=ctypes.c_void_p; import _winapi
def odd(k,w,**more):
    d,a=go("w%d"%k,w[1],w[2],**more); c,l,o=run(a); left=sorted(marks(d)) if os.path.isdir(d) else []; return c in(1,2) and not left and "PLANT READY" not in o and len(l)>8 and not l.startswith("at "),"%s: exit %d, %s%s"%(w[0],c,l[:200],"; left there: %s"%left if left else "")
with cf.ThreadPoolExecutor(5) as ex:
    F=[ex.submit(odd,k,w) for k,w in enumerate(W)]+[ex.submit(odd,100+k,(n,{},()),raw=r) for k,(n,r) in enumerate([("an empty order",b""),("half an order",json.dumps(GOOD).encode()[:90]),("a list",b"[]"),("null",b"null"),("UTF-16",json.dumps(GOOD).encode("utf-16"))])]
    nolic=os.path.join(O,"generator","src"); os.makedirs(nolic); open(os.path.join(nolic,"index.js"),"w").write("export const x = 1\n"); F.append(ex.submit(odd,200,("no licence beside the generator",{"treegen":nolic},())))
    for f in F: say(*f.result())
for a in ([],["--list"],["--list",G],[os.path.join(O,"none.json")]): c,l,o=run([N,os.path.join(H,"plant_make.mjs"),*a]); say(c in(1,2) and len(l)>8,"called with %s: exit %d, %s"%(a[:1],c,l[:150]))
# a good one, and what becomes of it
d,a=go("s",{"seeds":[1,2],"groups":[{"name":"bush_t_group","count":4,"radius":1,"apart":.3}]}); c,l,o=run(a); k,miss=whole(d); m=marks(d); say(c==0 and k==3 and not miss and l.startswith("PLANT READY"),"a good order: exit %d, %d blueprints, missing %s"%(c,k,miss))
c,l,o=run(a); n=marks(d); say(c==0 and {k:v for k,v in n.items() if not k.endswith("t.json")}=={k:v for k,v in m.items() if not k.endswith("t.json")},"the same again: the same files bit for bit (but the report's seconds)"); m=n
d,b=go("s",{"texconv":os.path.join(os.environ["SystemRoot"],"System32","where.exe"),"seeds":[3]}); c,l,o=run(b); say(c==1 and marks(d)==m,"a run over it that fails at the pictures: the old set as it was (%s)"%l[:120])
d,b=go("s",{"seeds":[3]}); 
for f,share in(("bush_t_albedo.dds",1),("bush_t_prop.bp",3),("bush_t.json",3),("bush_t_group_lod3.scm",3)): h=held(os.path.join(d,f),share); c,l,o=run(b); K.CloseHandle(h); say(c==1 and marks(d)==m and "open in another program" in l,"%s of it is open in another program: exit %d, %s"%(f,c,l[-150:]))
# killed while the sets change places, at many moments: the next run (which fails at the pictures here) has put the older set back whole, or the new one is whole
late=0; no=lambda m:{k:v for k,v in m.items() if k!="bush_t.json"}   # (the report holds the seconds it took)
for k in range(6):
    p=subprocess.Popen(b,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); t=time.time(); j=os.path.join(d,".before_bush_t","changes")
    while time.time()-t<60 and p.poll() is None and not os.path.exists(j): pass
    time.sleep(.0008*k); subprocess.run(["taskkill","/F","/T","/PID",str(p.pid)],capture_output=True) if k%2 else p.kill(); p.communicate(); late+=os.path.exists(j); go("s",{"texconv":os.path.join(os.environ["SystemRoot"],"System32","where.exe"),"seeds":[3]}); run(b); x=marks(d); g,miss=whole(d)
    if not(no(x)==no(m) and "bush_t.json" in x) and not(g==1 and not miss and "bush_t_b_prop.bp" not in x): say(False,"killed at the change %d: %d blueprints, missing %s, other than before: %s"%(k,g,miss,sorted(f for f in set(x)|set(m) if x.get(f)!=m.get(f)))); go("s",{"seeds":[3]}); break
    go("s",{"seeds":[1,2],"groups":[{"name":"bush_t_group","count":4,"radius":1,"apart":.3}]}); run(b); go("s",{"seeds":[3]})
else: say(late>1,"killed while the sets change places, 6 times (%d in the middle of it): always one whole set, the older or the new one"%late)
m=marks(d)
p=subprocess.Popen(b,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); t=time.time()
while time.time()-t<60 and not any(k.startswith(".making") and "lod3" in k for k in marks(d)): time.sleep(.05)
subprocess.run(["taskkill","/F","/T","/PID",str(p.pid)],capture_output=True); p.communicate(); x=marks(d); say({k:v for k,v in x.items() if not k.startswith(".making")}==m and any(".making" in k for k in x) and not any(k.endswith(".bp") for k in x if ".making" in k),"stopped half way: the old set as it was, no blueprint among the half made")
c,l,o=run(b); k,miss=whole(d); say(c==0 and k==1 and not miss and "bush_t_group_lod0.scm" not in marks(d),"started again, now with one plant and no group: %d blueprint, missing %s, nothing left of the older set or the stopped run"%(k,miss))
d,b=go("t",{}); os.makedirs(d); open(os.path.join(d,"bush_t_prop.bp"),"w").write("-- mine"); c,l,o=run(b); say(c==1 and open(os.path.join(d,"bush_t_prop.bp")).read()=="-- mine","somebody else's plant of that name: %s"%l[:170])
for k,(f,more) in enumerate([("bush_t_albedo.dds",{}),("bush_t_order.json",{}),("bush_t_lod2.scm",{}),("g_prop.bp",{"groups":[{"name":"g","count":3,"radius":2}]})]): d,b=go("t%d"%k,more); os.makedirs(d); open(os.path.join(d,f),"w").write("mine"); c,l,o=run(b); say(c==1 and marks(d).keys()=={f} and open(os.path.join(d,f)).read()=="mine","somebody else's %s: %s"%(f,l[-120:]))
d,b=go("t9",{}); run(b); open(os.path.join(d,"bush_t_b_prop.bp"),"w").write("mine"); m=marks(d); go("t9",{"seeds":[1,2]}); c,l,o=run(b); say(c==1 and marks(d)==m,"a file of somebody's where the larger set wants its second plant: %s"%l[-120:])
os.remove(os.path.join(d,"bush_t_b_prop.bp")); v=os.path.join(O,"victim"); os.makedirs(v); open(os.path.join(v,"g_prop.bp"),"w").write("keep"); open(os.path.join(d,"mine.txt"),"w").write("keep"); _winapi.CreateJunction(v,os.path.join(d,"groups")); r=os.path.join(d,"bush_t.json"); j=json.load(open(r)); j["files"]+=["mine.txt","groups/g_prop.bp","../order.json"]; j["groups"]=[{"name":"g"}]; json.dump(j,open(r,"w"))
c,l,o=run(b); say(os.path.exists(os.path.join(v,"g_prop.bp")) and os.path.exists(os.path.join(d,"mine.txt")) and os.path.exists(os.path.join(O,"t9","order.json")),"a report that names files which are not the set's, one behind a link: none of them is touched (exit %d, %s)"%(c,l[-100:]))
d,b=go("two",{"seeds":[1,2]}); q=os.path.join(O,"two","other.json"); j=json.load(open(b[2])); j["seeds"]=[5]; json.dump(j,open(q,"w")); P=[subprocess.Popen([*b[:2],f],stdout=subprocess.PIPE,stderr=subprocess.STDOUT) for f in(b[2],q)]; R=[p.communicate()[0].decode("utf-8","replace").strip().split("\n")[-1] for p in P]; k,miss=whole(d); say(sorted(p.returncode for p in P)==[0,1] and not miss and k==len(json.load(open(os.path.join(d,"bush_t.json")))["seeds"]) and any("another run" in l for l in R),"two runs of one set at once: one is refused, the other's set is whole (%s)"%[l[-60:] for l in R])
d,b=go("five",{"seeds":[1,2,3,4,5,6],"heights":[1,1,1,1,2,.5]}); c,l,o=run(b); r=json.load(open(os.path.join(d,"bush_t.json")))
def high(f): b=open(f,"rb").read(); at,n=struct.unpack_from("<I",b,16)[0],struct.unpack_from("<I",b,24)[0]; return max(struct.unpack_from("<f",b,at+68*i+4)[0] for i in range(n))
q=[(high(os.path.join(d,"bush_t%s_lod0.scm"%x)),high(os.path.join(d,"bush_t%s_lod3.scm"%x))) for x in("","_b","_e","_f")]; say(c==0 and all(abs(a/b-1)<.15 for a,b in q),"six plants, the fifth twice as high, the sixth half: as high from afar as from near (%s)"%", ".join("%.2f / %.2f"%x for x in q))
d,b=go("u",{"name":"tree_u","own":False,"virtual":"/maps/x/env/trees","groups":[{"name":"u_group","count":3,"radius":2}]}); c,l,o=run(b); k,miss=whole(d); say(c==0 and k==2 and not miss and os.path.exists(os.path.join(d,"groups","u_group_prop.bp")),"laid out as a map's folder: exit %d, %d blueprints, missing %s"%(c,k,miss))
m=marks(d)
d,b=go("v",{"name":"tree_v","own":False,"virtual":"/maps/x/env/trees"},where=d); c,l,o=run(b); k,miss=whole(d); say(c==0 and k==3 and not miss,"a second set in the same folder: both are there (%d blueprints, missing %s)"%(k,miss))
say({k:v for k,v in marks(d).items() if k in m}==m,"and the first one's files are as they were")
o=json.load(open(os.path.join(d,"tree_u.json"))); o.pop("files"); json.dump(o,open(os.path.join(d,"tree_u.json"),"w")); d,b=go("v2",{"name":"u_group"},where=d); c,l,o=run(b); e=c; m=marks(d); d,b=go("v3",{"name":"tree_u","own":False,"virtual":"/maps/x/env/trees"},where=d); c,l,o=run(b); x=marks(d); say(e==c==0 and all(x.get(k)==v for k,v in m.items() if not k.startswith(("tree_u","groups/"))) and not any(k.startswith("groups/") for k in x),"a report of before today (no list of files): only that set's group goes, not the plant of the same name beside it (exit %d, %s)"%(c,l[-60:]))
# an older file that is held open while it waits to be deleted: the new set stays the new set
import threading
d,b=go("late",{}); run(b); m=marks(d); go("late",{"levels":[240,120,40,6]}); f=os.path.join(d,".before_bush_t","set","bush_t_lod0.scm"); got=[]; stop=[]
def catch():
    while not stop and not got:
        try: got.append(held(f,3))
        except AssertionError: pass
w=threading.Thread(target=catch); w.start(); c,l,o=run(b); stop.append(1); w.join(); n=marks(d); [K.CloseHandle(h) for h in got]; new={k:v for k,v in n.items() if not k.startswith(".before")}
go("late",{"texconv":os.path.join(os.environ["SystemRoot"],"System32","where.exe")}); e,_,_=run(b); say(bool(got) and c==0 and e==1 and marks(d)==new and new["bush_t_lod0.scm"]!=m["bush_t_lod0.scm"],"an older file held open while it is to be deleted (%s), then a run that fails: the new set is whole and new"%("caught" if got else "NOT CAUGHT"))
# a set killed while it changes, then another set that wants a file of it
for k in range(15):
    d,b=go("k%d"%k,{"name":"tree_x","own":False,"virtual":"/maps/x/env/trees"}); run(b); go("k%d"%k,{"name":"tree_x","own":False,"virtual":"/maps/x/env/trees","groups":[{"name":"g","count":3,"radius":2}]}); j=os.path.join(d,".before_tree_x","changes"); p=subprocess.Popen(b,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    while p.poll() is None and not os.path.exists(j): pass
    p.kill(); p.wait()
    if os.path.exists(j) and not os.path.exists(os.path.join(d,"groups","g_prop.bp")): break
_,y=go("y",{"name":"tree_y","own":False,"virtual":"/maps/x/env/trees","groups":[{"name":"g","count":4,"radius":2}]},where=d); c,l,o=run(y); e,_,_=run(b); z=marks(d); r,q,_=run(y); say(os.path.exists(os.path.join(d,"tree_x.json")) and c==1 and "tree_x" in l and e==0 and r==1 and marks(d)==z and not whole(d)[1],"a set killed in its change (try %d), another that wants its group: refused (%s), the first is made again whole, and the other refused still"%(k+1,l[-120:]))
# two different sets at once in one folder; an order that lies where its copy goes
d,b=go("both",{"name":"tree_x","own":False}); _,y=go("both2",{"name":"tree_y","own":False},where=d); P=[subprocess.Popen(a,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL) for a in(b,y)]; R=[p.wait() for p in P]; k,miss=whole(d); say(R==[0,0] and k==2 and not miss,"two sets at once in one folder: exits %s, %d blueprints, missing %s"%(R,k,miss))
d,b=go("lies",{}); os.makedirs(d); f=os.path.join(d,"bush_t_order.json"); os.replace(b[2],f); a=open(f,"rb").read(); c,l,o=run([*b[:2],f]); k,miss=whole(d); say(c==0 and k==1 and not miss,"an order that lies where its copy goes: exit %d"%c)
for k in range(10):   # killed when it is put away: the same call finds it, and a report saved again meanwhile harms nothing
    p=subprocess.Popen([*b[:2],f],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    while p.poll() is None and os.path.exists(f): pass
    p.kill(); p.wait()
    if not os.path.exists(f): break
gone=not os.path.exists(f); c,l,o=run([*b[:2],f]); k,miss=whole(d); say(gone and c==0 and k==1 and not miss,"and killed while that order is put away (%s): the same call makes the set, exit %d"%("caught" if gone else "NOT CAUGHT",c))
d,b=go("w \u00e4\u4e2d",{"groups":[{"name":"g","count":30,"radius":.3,"apart":2}],"levels":[8,8,8,6]}); c,l,o=run(b); k,miss=whole(d); say(c==0 and k==2 and not miss and "has room for" in o,"a folder with other letters, levels of 8 triangles, a group with too little room: exit %d, %s"%(c,next((x.strip() for x in o.split("\n") if "has room" in x),l)))
print("odd orders: %s"%("all as they should be" if not bad else "%d wrong"%bad)); sys.exit(bad>0)
