# F3 window size in real TC / DC. tc_size.py tc|dc exe cfg(ini or dir) mediaini[;mediaini] file otherfile
import sys; src=open('tests/tc_full.py',encoding='utf-8').read(); exec(src[:src.index('ini,out,file=')])
import os
kind,exe,cfg,inis,file,other=sys.argv[1:7]; V='ms74ro.MediaView.View'
def setini(**k):
    for f in inis.split(';'): open(f,'w').write('[MediaView]\nVolume=0\nMute=1\n'+''.join('%s=%s\n'%x for x in k.items()))
def getini():
    f=max(inis.split(';'),key=os.path.getmtime); return ' '.join(l.strip() for l in open(f) if l.startswith(('Keep','Window')))
def rect(h): q=w.RECT(); u.GetWindowRect(h,c.byref(q)); return (q.left,q.top,q.right,q.bottom)
def viewer(p): return next((h for h in wins(p) if cls(h) in('TLister','Window') and u.GetAncestor(h,2)==h and u.IsWindowVisible(h)),None)
def go(name,f,act=None):
    a=[exe,'/i='+cfg,'/S=L',f] if kind=='tc' else [exe,'--no-splash','--config-dir='+cfg,'-P','L','-L',os.path.dirname(f)]
    pr=subprocess.Popen(a); seen=[]
    try:
        if kind=='dc':
            time.sleep(4); g=next(h for h in wins(pr.pid) if cls(h)=='TTOTAL_CMD'); l=F(g); u.PostMessageW(l,0x100,0x23,1); time.sleep(.4); u.PostMessageW(l,0x100,0x72,1)
        t=time.time()
        while time.time()-t<4:
            h=viewer(pr.pid)
            if h:
                r=(rect(h),bool(u.IsZoomed(h)))
                if not seen or seen[-1][1]!=r: seen.append((round(time.time()-t,3),r))
            time.sleep(.002)
        h=viewer(pr.pid); print('#',name,'media view:',any(cls(x)==V for x in wins(pr.pid))); print('   seen',seen)
        if act and h: act(h); time.sleep(.6); print('   set ',rect(h),bool(u.IsZoomed(h)))
        if h: u.PostMessageW(h,0x10,0,0); time.sleep(1.5)
        print('   ini ',getini())
    finally:
        if pr.poll() is None: pr.terminate(); pr.wait()
class G(c.Structure): _fields_=[('cb',w.DWORD),('fl',w.DWORD),('a',w.HWND),('focus',w.HWND),('cap',w.HWND),('m',w.HWND),('ms',w.HWND),('ca',w.HWND),('r',w.RECT)]
def F(h): g=G(); g.cb=c.sizeof(G); u.GetGUIThreadInfo(u.GetWindowThreadProcessId(h,None),c.byref(g)); return g.focus
mv=lambda x,y,W,H: (lambda h: u.SetWindowPos(h,0,x,y,W,H,0x14))
setini(KeepWindow=0); go('off, resized',file,mv(300,200,1200,700)); go('off again: host size expected',file)
setini(KeepWindow=1); go('on, resized',file,mv(300,200,1200,700)); go('on again: 300,200,1500,900 expected',file)
go('other file: host size expected',other) if kind=='tc' else None
go('maximize',file,lambda h:u.ShowWindow(h,3)); go('maximized expected, then restore',file,lambda h:u.ShowWindow(h,9)); go('normal expected',file)
def snap(h):
    u.SetForegroundWindow(h); time.sleep(.3)
    if u.GetForegroundWindow()!=h: print('   not in front, snap skipped'); return
    for k,f in((0x5B,0),(0x25,0),(0x25,2),(0x5B,2)): u.keybd_event(k,0,f|1,0)
    time.sleep(.8)
setini(KeepWindow=1,WindowLeft=9000,WindowTop=200,WindowRight=10000,WindowBottom=800); go('monitor gone: centered 1000x600 expected',file)
if kind=='tc': go('snapped left',file,snap); go('left half expected',file)
