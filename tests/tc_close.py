import ctypes as c, sys, time, subprocess
from ctypes import wintypes as w
from PIL import ImageGrab
u=c.windll.user32; u.SetProcessDpiAwarenessContext(c.c_void_p(-4))
u.GetForegroundWindow.restype=w.HWND
P=c.WINFUNCTYPE(c.c_bool,w.HWND,w.LPARAM)
def cls(h): b=c.create_unicode_buffer(100); u.GetClassNameW(h,b,100); return b.value
def pid(h): d=w.DWORD(); u.GetWindowThreadProcessId(h,c.byref(d)); return d.value
def wins(proc):
    r=[]
    def ch(h,l): r.append(h); return True
    cb=P(ch)
    def top(h,l):
        if pid(h)==proc: r.append(h); u.EnumChildWindows(h,cb,0)
        return True
    u.EnumWindows(P(top),0); return r
def show(tag,proc):
    print('--',tag,'foreground:',cls(u.GetForegroundWindow()))
    for h in wins(proc):
        n=cls(h)
        if 'MediaView' in n or n in('TLister','TTOTAL_CMD') or n.startswith('mpv'):
            q=w.RECT(); u.GetWindowRect(h,c.byref(q)); print('  ',n,(q.left,q.top,q.right,q.bottom),'vis',u.IsWindowVisible(h),hex(u.GetWindowLongW(h,-16)&0xffffffff))
    ImageGrab.grab().save(sys.argv[2]+'/'+tag+'.png')
import os
ini,out,d=sys.argv[1:4]
mv=os.path.join(os.path.dirname(ini),'MediaView.ini'); alt=sys.argv[4]
def setopt(x):
    for f in (mv,alt): open(f,'w').write('[MediaView]\nVolume=10\nCloseAtEnd=%d\n'%x)
def title(h): b=c.create_unicode_buffer(300); u.GetWindowTextW(h,b,300); return b.value
def get(p,n): return next((h for h in wins(p) if cls(h)==n and u.IsWindowVisible(h)),None)
def track(p,secs,full=False):
    t0=time.time(); last=None; did=False
    while time.time()-t0<secs:
        l=get(p,'TLister'); s=title(l) if l else 'CLOSED'
        m=get(p,'ms74ro.MediaView.View')
        if full and m and not did and time.time()-t0>1: u.PostMessageW(m,0x100,0x46,0); did=True
        if s!=last: print('   %.1fs %s'%(time.time()-t0,s)); last=s
        time.sleep(.05)
def lister(opt,f,secs,full=False):
    setopt(opt); print('option',opt,f,'FULL' if full else '')
    pr=subprocess.Popen([r'C:\totalcmd\TOTALCMD64.EXE','/i='+ini,'/S=L',os.path.join(d,f)])
    try: track(pr.pid,secs,full)
    finally:
        if pr.poll() is None: pr.terminate()
lister(0,'a.mp3',6); lister(1,'a.mp3',6); lister(1,'b.mkv',6); lister(1,'b.mkv',7,True)
setopt(1); print('two files selected, option 1')
pr=subprocess.Popen([r'C:\totalcmd\TOTALCMD64.EXE','/N','/i='+ini,'/P','/L='+d+'\\'])
try:
    time.sleep(2.5)
    for h in wins(pr.pid):
        if cls(h)=='TICONLIBCHANGEDLG': u.PostMessageW(h,0x10,0,0)
    time.sleep(1); main=get(pr.pid,'TTOTAL_CMD')
    u.PostMessageW(main,0x433,523,0); time.sleep(.5); u.PostMessageW(main,0x433,903,0); track(pr.pid,10)
finally: pr.terminate()
