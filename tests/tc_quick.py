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
ini,out,file=sys.argv[1:4]
def view(p): return next((h for h in wins(p) if cls(h)=='ms74ro.MediaView.View'),None)
def wait(p,want=True):
    for _ in range(40):
        time.sleep(.2)
        if bool(view(p))==want: return view(p)
    return view(p)
# 1. Esc in Lister closes it
pr=subprocess.Popen([r'C:\totalcmd\TOTALCMD64.EXE','/i='+ini,'/S=L',file])
try:
    m=wait(pr.pid); time.sleep(1); u.PostMessageW(m,0x100,0x1B,0); wait(pr.pid,False); time.sleep(.5)
    print('Esc closes Lister:', not view(pr.pid), 'process ended:', pr.poll() is not None)
finally:
    if pr.poll() is None: pr.terminate()
# 2. Quick View -> double click -> full screen -> Esc
pr=subprocess.Popen([r'C:\totalcmd\TOTALCMD64.EXE','/N','/i='+ini,'/P','/L='+file])
try:
    main=None
    for _ in range(50):
        time.sleep(.2); main=next((h for h in wins(pr.pid) if cls(h)=='TTOTAL_CMD' and u.IsWindowVisible(h)),None)
        if main: break
    time.sleep(1.5); u.PostMessageW(main,0x400+51,304,0); m=wait(pr.pid)
    print('quick view:',bool(m))
    if m:
        time.sleep(1.2); show('1_quick',pr.pid)
        vid=next(h for h in wins(pr.pid) if cls(h)=='ms74ro.MediaView.Video'); L=(60<<16)|60
        for msg,wp in((0x201,1),(0x202,0),(0x203,1),(0x202,0)): u.PostMessageW(vid,msg,wp,L)
        time.sleep(1); show('2_quick_full',pr.pid)
        bar=next(h for h in wins(pr.pid) if cls(h)=='ms74ro.MediaView.Bar'); u.PostMessageW(bar,0x2A3,0,0); time.sleep(3); show('3_quick_full_later',pr.pid)
        u.PostMessageW(m,0x100,0x1B,0); time.sleep(.8); show('4_quick_back',pr.pid)
finally: pr.terminate()
