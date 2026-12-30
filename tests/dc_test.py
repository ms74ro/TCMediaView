import subprocess,sys,time,os
src=open('tests/tc_full.py',encoding='utf-8').read(); exec(src[:src.index('ini,out,file=')])
exe,out,cfg,d=sys.argv[1:5]
class G(c.Structure): _fields_=[('cb',w.DWORD),('fl',w.DWORD),('a',w.HWND),('focus',w.HWND),('cap',w.HWND),('m',w.HWND),('ms',w.HWND),('ca',w.HWND),('r',w.RECT)]
def focus(p):
    h=get(p,'TTOTAL_CMD'); t=u.GetWindowThreadProcessId(h,None); g=G(); g.cb=c.sizeof(G); u.GetGUIThreadInfo(t,c.byref(g)); return g.focus
def get(p,n): return next((h for h in wins(p) if cls(h)==n and u.IsWindowVisible(h)),None)
def key(h,k): u.PostMessageW(h,0x100,k,1); u.PostMessageW(h,0x101,k,0xC0000001)
def setopt(x):
    for f in (os.path.join(cfg,'MediaView.ini'),os.path.join(os.path.dirname(exe),'plugins','wlx','MediaView','MediaView.ini')):
        open(f,'w').write('[MediaView]\nVolume=10\nCloseAtEnd=%d\n'%x)
def tops(p): return [cls(h) for h in wins(p) if u.GetAncestor(h,2)==h and u.IsWindowVisible(h)]
def start():
    pr=subprocess.Popen([exe,'--no-splash','--config-dir='+cfg,'-P','L','-L',d]); time.sleep(4); return pr
def foc(p): f=focus(p); return (f,cls(f) if f else None)
V='ms74ro.MediaView.View'
def run(name,opt,quick):
    setopt(opt); pr=start(); print('#',name)
    try:
        f=focus(pr.pid); key(f,0x23); time.sleep(.4)            # End: last file = b.mkv
        print('  list focus',foc(pr.pid)); key(f,0x7B if quick else 0x72)
        m=None
        for _ in range(40):
            time.sleep(.1); m=get(pr.pid,V)
            if m: break
        time.sleep(.5); print('  view',bool(m),'focus',foc(pr.pid),'root',cls(u.GetAncestor(m,2)) if m else None); show(name+'_1',pr.pid)
        if not m: return
        if opt: 
            for i in range(8): time.sleep(.6); print('  t+%.1f view=%s alive=%s windows=%s'%(i*.6,bool(get(pr.pid,V)),pr.poll() is None,tops(pr.pid)))
            return
        vid=get(pr.pid,'ms74ro.MediaView.Video'); L=(60<<16)|60
        for a,b in((0x201,1),(0x202,0),(0x203,1),(0x202,0)): u.PostMessageW(vid,a,b,L)
        time.sleep(.8); show(name+'_2full',pr.pid)
        u.PostMessageW(m,0x100,0x1B,0); time.sleep(.8); show(name+'_3back',pr.pid); print('  focus after full',foc(pr.pid))
        if quick:
            key(f,0x26); time.sleep(1); print('  after Up: view',bool(get(pr.pid,V)),'focus',foc(pr.pid)); show(name+'_4up',pr.pid)
        else:
            u.PostMessageW(get(pr.pid,V),0x100,0x1B,0); time.sleep(1); print('  after Esc: view',bool(get(pr.pid,V)),'alive',pr.poll() is None,tops(pr.pid))
    finally:
        if pr.poll() is None: pr.terminate()
run('f3',0,False); run('quick',0,True); run('close_f3',1,False); run('close_quick',1,True)
