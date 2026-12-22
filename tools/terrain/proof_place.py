"""proof_place.py [terrain.exe]: what becomes of the map that is there already. The same again replaces it; one changed by hand is put aside whole; one with faults does not replace a good one; a run that is stopped leaves the old
one as it was; files the new map has no more go; a folder whose name has letters beyond a to z works. Each run
makes a folder of its own in out; it stays there (one file in it is made read-only and one folder is a junction)."""
import hashlib,os,shutil,subprocess,sys,time
sys.stdout.reconfigure(errors="replace"); H=os.path.dirname(os.path.abspath(__file__)); X=sys.argv[1] if len(sys.argv)>1 else os.path.join(H,"build","terrain.exe"); O=os.path.join(H,"out","proof_pl\u00e4ce \u00f6\u4e2d "+time.strftime("%Y%m%d_%H%M%S")); M=os.path.join(O,"maps","TX_CORNER"); bad=0
A=[X,"run",os.path.join(H,"settings","corner.json"),"--cpu","--threads","6","--out",O,"--set","pictures={}","--set","moving_water.steps=60","--set","rivers.steps=[40,14,7,4]"]
def run(*more): r=subprocess.run(A+[v for m in more for v in("--set",m)],capture_output=True,text=True,encoding="utf-8",errors="replace"); return r.returncode,r.stdout+r.stderr
def all_of(d=M): return {os.path.relpath(os.path.join(r,k),d):hashlib.sha256(open(os.path.join(r,k),"rb").read()).hexdigest() for r,_,n in os.walk(d) for k in n}
def say(ok,t,o=""):
    global bad; bad+=not ok; print(("ok    " if ok else "FAIL  ")+t+("" if ok else "\n"+o[-700:]),flush=True)
c,o=run(); a=all_of(); say(c==0 and len(a)>20,"a map in a folder with letters beyond a to z: exit %d, %d files"%(c,len(a)),o)
c,o=run(); say(c==0 and all_of()==a and not os.path.exists(os.path.join(O,"changed")),"the same again: the same files, nothing put aside",o)
c,o=run("streams.on=false"); b=all_of(); say(c==0 and any("river_" in k for k in a) and not any("river_" in k for k in b),"a map without rivers leaves none of the old ones' files",o)
c,o=run("game.planted_fault=\"kept\""); say(c==1 and all_of()==b and "does not replace" in o,"a map with a fault does not replace the good one",o)
c,o=run('scenery={"planted_fault":"air"}'); say(c==1 and all_of()==b,"nor does one whose scenery has a fault",o)
shutil.rmtree(os.path.join(O,".making"),ignore_errors=True)    # (an earlier fault's: it must be this run's own file that is waited for)
p=subprocess.Popen(A+["--set","seed=9"],stdout=subprocess.PIPE,stderr=subprocess.STDOUT); mk=os.path.join(O,".making","TX_CORNER","TX_CORNER.scmap"); t=time.time()
while p.poll() is None and not os.path.exists(mk) and time.time()-t<300: time.sleep(0.005)
stopped=p.poll() is None; p.kill(); p.communicate(); say(stopped and os.path.exists(mk) and all_of()==b,"stopped after the map's file and before its scenery: the old map as it was")
with open(os.path.join(M,"TX_CORNER_save.lua"),"ab") as f: f.write(b"-- by hand\n")
h=all_of(); c,o=run("game.planted_fault=\"kept\""); say(c==1 and all_of()==h and "that one stays" in o,"changed by hand, and the new one has a fault: it stays",o)
c,o=run(); d=os.path.join(O,"changed","TX_CORNER_1"); say(c==0 and os.path.isdir(d) and all_of(d)==h and all_of()==a,"changed by hand: put aside whole, the new one in its place",o)
open(os.path.join(M,"mine.txt"),"w").write("x"); c,o=run(); say(c==0 and os.path.isfile(os.path.join(O,"changed","TX_CORNER_2","mine.txt")),"a file more in it: put aside too",o)
hold=open(os.path.join(M,"TX_CORNER.scmap"),"rb"); x=all_of(); c,o=run("seed=9"); hold.close(); say((c==0 and "terrain:" not in o) or (c==1 and "waits for its place" in o and all_of()==x),"a file held open by another program: exit %d, %s"%(c,o[o.find("terrain:"):].strip()[:160] if c else "replaced all the same"),o)
c,o=run(); say(c==0 and all_of()==a,"and the next run is well again",o)
c,o=run('game.name="tx_corner"'); say(c==1 and "another map has this name" in o and all_of()==a,"the same name in other letters is refused, nothing lost",o)
os.makedirs(os.path.join(O,".before"),exist_ok=True); os.rename(M,os.path.join(O,".before","TX_CORNER")); c,o=run("game.planted_fault=\"kept\""); say(c==1 and all_of()==a,"stopped between the two moves: the next run brings the old map back",o)
W=os.path.join(O,".before","TX_CORNER"); C=lambda: sorted(os.listdir(os.path.join(O,"changed")))
shutil.copytree(M,W); n=C(); c,o=run(); say(c==0 and not os.path.exists(W) and C()==n and all_of()==a,"both the old and the new one are there and whole: the old one goes",o)
shutil.copytree(M,W); open(os.path.join(W,"TX_CORNER_save.lua"),"ab").write(b"-- by hand\n"); w=all_of(W); c,o=run(); d=[k for k in C() if k not in n]; say(c==0 and not os.path.exists(W) and len(d)==1 and all_of(os.path.join(O,"changed",d[0]))==w,"both are there and somebody worked on the old one: it is put aside whole",o); n=C()
os.makedirs(os.path.dirname(W),exist_ok=True); os.rename(M,W); os.makedirs(M); open(os.path.join(M,"stray.txt"),"w").write("x"); w=all_of(W); c,o=run(); d=[k for k in C() if k not in n]; say(c==1 and len(d)==1 and all_of(os.path.join(O,"changed",d[0]))==w and all_of()!={},"the good map waits beside and somebody's file lies in its place: neither is lost",o); n=C()
shutil.rmtree(M); shutil.copytree(os.path.join(O,"changed",d[0]),M); q=os.path.join(M,"TX_CORNER.scmap"); os.chmod(q,0o444); c,o=run(); say(c==0 and all_of()==a and not os.path.exists(W),"a file in the old map that may not be deleted: the new one is in its place",o)
J=os.path.join(O,"real layers"); L=os.path.join(M,"env","layers"); os.rename(L,J); subprocess.run(["cmd","/c","mklink","/J",L,J],capture_output=True); j=all_of(J); c,o=run(); say(c==0 and os.path.isdir(L) and len(j)>10 and all_of(J)==j,"a junction in the old map: what lies behind it stays",o)
p=subprocess.Popen(A,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); lk=os.path.join(O,".making","lock"); t=time.time()
while p.poll() is None and not os.path.exists(lk) and time.time()-t<60: time.sleep(0.01)
c,o=run(); p.communicate(); say(c==1 and "another run" in o and p.returncode==0 and all_of()==a,"a second run in the same folder is refused, the first ends well",o)
sys.exit(bad>0)
