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
pr=subprocess.Popen([r'C:\totalcmd\TOTALCMD64.EXE','/i='+ini,'/S=L',file])
try:
    m=None
    for _ in range(60):
        time.sleep(.2)
        m=next((h for h in wins(pr.pid) if cls(h)=='ms74ro.MediaView.View'),None)
        if m: break
    print('pid',pr.pid,'view',m); print(subprocess.run(['powershell','-NoProfile','-Command','(Get-Process -Id %d).Modules | Where-Object { $_.ModuleName -match ''MediaView|libmpv'' } | ForEach-Object { $_.FileName }'%pr.pid],capture_output=True,text=True).stdout)
    if not m:
        for h in wins(pr.pid): print('  ',cls(h),u.IsWindowVisible(h))
    time.sleep(1.5); show('1_lister',pr.pid)
    if m:
        u.PostMessageW(m,0x100,0x46,0); time.sleep(.8); show('2_full',pr.pid)
        time.sleep(3.5); show('3_full_later',pr.pid)
        bar=next(h for h in wins(pr.pid) if cls(h)=='ms74ro.MediaView.Bar'); u.PostMessageW(bar,0x2A3,0,0); time.sleep(.2); u.PostMessageW(m,0x113,2,0); time.sleep(.8); show('4_full_barhidden',pr.pid)
        u.PostMessageW(m,0x100,0x1B,0); time.sleep(.8); show('5_back',pr.pid)
    if m:
        u.PostMessageW(m,0x100,0x46,0); time.sleep(.5); u.PostMessageW(m,0x100,0x49,0); time.sleep(.5); c0=pr.pid; show('6_full_info',pr.pid); u.PostMessageW(m,0x100,0x49,0); u.PostMessageW(m,0x100,0x1B,0); time.sleep(.5)
finally: pr.terminate()



