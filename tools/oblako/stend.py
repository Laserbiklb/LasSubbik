# Стенд для проверки установщика: пробная копия с урезанными правами на невидимом рабочем столе.
# Своя копия «LasSubbik 2 Proba» настоящую программу не трогает. Обновления раздаёт сам, со 127.0.0.1.
import ctypes as C, ctypes.wintypes as W, sys, os, time, struct, zlib, json, http.server, threading, re
HERE=os.path.abspath(sys.argv[2]); os.makedirs(HERE,exist_ok=True); DESK='LasStend'; ID='LasSubbik2Proba'
LA=os.environ['LOCALAPPDATA']; RA=os.environ['APPDATA']; ROOT=os.path.join(LA,ID)
u=C.WinDLL('user32',use_last_error=True); u.SetProcessDpiAwarenessContext(C.c_void_p(-4)); k=C.WinDLL('kernel32',use_last_error=True); a=C.WinDLL('advapi32',use_last_error=True); g=C.WinDLL('gdi32')
u.CreateDesktopW.restype=W.HANDLE; k.GetCurrentProcess.restype=W.HANDLE; k.OpenProcess.restype=W.HANDLE
class SI(C.Structure): _fields_=[('cb',W.DWORD),('r',W.LPWSTR),('desk',W.LPWSTR),('t',W.LPWSTR)]+[(n,W.DWORD) for n in 'x y xs ys xc yc fa fl'.split()]+[('sw',W.WORD),('r2',W.WORD),('r3',C.c_void_p),('i',W.HANDLE),('o',W.HANDLE),('e',W.HANDLE)]
class PI(C.Structure): _fields_=[('p',W.HANDLE),('t',W.HANDLE),('pid',W.DWORD),('tid',W.DWORD)]
desk=u.CreateDesktopW(DESK,None,None,0,0x10000000,None)
def token():
    t=W.HANDLE(); n=W.HANDLE()
    a.OpenProcessToken(W.HANDLE(k.GetCurrentProcess()),0xF01FF,C.byref(t))
    assert a.CreateRestrictedToken(t,4,0,None,0,None,0,None,C.byref(n)),C.get_last_error()   # LUA_TOKEN: как у обычного пользователя
    sid=C.c_void_p(); a.ConvertStringSidToSidW('S-1-16-8192',C.byref(sid))
    class L(C.Structure): _fields_=[('s',C.c_void_p),('a',W.DWORD)]
    l=L(sid.value,0x20); assert a.SetTokenInformation(n,25,C.byref(l),C.sizeof(l)+a.GetLengthSid(sid)),C.get_last_error()
    # владелец и права новых вещей — сам человек, как у настоящего обычного входа (без UAC у токена стоят «Администраторы»)
    b=C.create_string_buffer(256); z=W.DWORD(); a.GetTokenInformation(t,1,b,256,C.byref(z)); us=C.c_void_p.from_buffer(b).value
    o=C.c_void_p(us); assert a.SetTokenInformation(n,4,C.byref(o),8),C.get_last_error()
    st=C.c_wchar_p(); a.ConvertSidToStringSidW(C.c_void_p(us),C.byref(st)); sd=C.c_void_p()
    a.ConvertStringSecurityDescriptorToSecurityDescriptorW(f'D:(A;;GA;;;{st.value})(A;;GA;;;SY)',1,C.byref(sd),None)
    x=W.BOOL(); y=W.BOOL(); dl=C.c_void_p(); a.GetSecurityDescriptorDacl(sd,C.byref(x),C.byref(dl),C.byref(y))
    assert a.SetTokenInformation(n,6,C.byref(dl),8),C.get_last_error()
    return n
def run(line,wait=0):
    si=SI(); si.cb=C.sizeof(si); si.desk=DESK; pi=PI()
    assert a.CreateProcessAsUserW(token(),None,C.create_unicode_buffer(line),None,None,False,0x08000000,None,os.environ['USERPROFILE'],C.byref(si),C.byref(pi)),C.get_last_error()
    if not wait: return pi.pid
    r=k.WaitForSingleObject(pi.p,int(wait*1000)); c=W.DWORD(); k.GetExitCodeProcess(pi.p,C.byref(c)); return 'висит' if r else c.value
def windows():
    u.SetThreadDesktop(W.HANDLE(desk)); r=[]
    @C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
    def f(h,_):
        if u.IsWindowVisible(h):
            t=C.create_unicode_buffer(200); u.GetWindowTextW(h,t,200); q=W.RECT(); u.GetWindowRect(h,C.byref(q)); p=W.DWORD(); u.GetWindowThreadProcessId(h,C.byref(p))
            if q.right-q.left>50: r.append((h,t.value,(q.left,q.top,q.right-q.left,q.bottom-q.top),p.value))
        return True
    u.EnumDesktopWindows(W.HANDLE(desk),f,0); return r
def shot(h,name):
    q=W.RECT(); u.GetWindowRect(h,C.byref(q)); w,hh=q.right-q.left,q.bottom-q.top
    d0=u.GetDC(None); d=g.CreateCompatibleDC(d0); b=g.CreateCompatibleBitmap(d0,w,hh); g.SelectObject(d,b); u.PrintWindow(h,d,2)
    bi=struct.pack('<IiiHHIIiiII',40,w,-hh,1,32,0,0,0,0,0,0); buf=C.create_string_buffer(w*hh*4); g.GetDIBits(d,b,0,hh,buf,C.create_string_buffer(bi,44),0)
    raw=buf.raw; rows=bytearray()
    for y in range(hh):
        l=raw[y*w*4:(y+1)*w*4]; o=bytearray(w*3); o[0::3]=l[2::4]; o[1::3]=l[1::4]; o[2::3]=l[0::4]; rows+=b'\0'+o
    ch=lambda t,x: struct.pack('>I',len(x))+t+x+struct.pack('>I',zlib.crc32(t+x))
    open(os.path.join(HERE,name),'wb').write(b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',w,hh,8,2,0,0,0))+ch(b'IDAT',zlib.compress(bytes(rows),6))+ch(b'IEND',b''))
def click(h,x,y):
    p=(y<<16)|x
    for m,v in ((0x200,0),(0x201,1),(0x202,0)): u.PostMessageW(h,m,v,p); time.sleep(.05)
def close(h): u.PostMessageW(h,0x10,0,0)
def procs():
    import subprocess
    o=subprocess.run(['powershell','-NoProfile','-Command',"Get-CimInstance Win32_Process | ? { $_.ExecutablePath -like '*LasSubbik2Proba*' } | % { \"$($_.ProcessId) $($_.Name) $($_.CommandLine)\" }"],capture_output=True,creationflags=0x08000000)
    return [l for l in o.stdout.decode('cp866','replace').splitlines() if l]
class H(http.server.BaseHTTPRequestHandler):
    protocol_version='HTTP/1.1'
    log=[]; mode=''
    def log_message(s,*x): pass
    def do_GET(s):
        n=s.path.rsplit('/',1)[1].split('?')[0]; p=os.path.join(OUT,n)
        if n=='update.json' and H.mode.startswith('list:'): p=H.mode[5:]
        if not os.path.exists(p): H.log.append(s.path+' 404'); s.send_response(404); s.send_header('Content-Length','0'); s.end_headers(); return
        d=open(p,'rb').read()
        if H.mode=='bad' and n.endswith('.nupkg'): d=d[:-100]+bytes(100)
        m=re.match(r'bytes=(\d+)-(\d*)',s.headers.get('Range','')); 
        if m:
            i=int(m[1]); j=int(m[2]) if m[2] else len(d)-1; j=min(j,len(d)-1); part=d[i:j+1]; s.send_response(206); s.send_header('Content-Range',f'bytes {i}-{j}/{len(d)}')
        else: part=d; s.send_response(200)
        H.log.append(f'{s.path} {len(part)}'); s.send_header('Accept-Ranges','bytes'); s.send_header('Content-Length',str(len(part))); s.end_headers(); s.wfile.write(part)
OUT=os.path.abspath(sys.argv[1])
def serve(): 
    s=http.server.ThreadingHTTPServer(('127.0.0.1',8791),H); threading.Thread(target=s.serve_forever,daemon=True).start(); return s
def tree(p,deep=2):
    r=[]
    for d,ds,fs in os.walk(p):
        if d[len(p):].count(os.sep)>=deep: ds[:]=[]
        for f in fs:
            # временный файл программа могла уже переименовать
            try: r.append(f'{os.path.relpath(os.path.join(d,f),p)} {os.path.getsize(os.path.join(d,f))}')
            except FileNotFoundError: pass
    return r
def reg():
    import winreg as R; o=[]
    def dump(p):
        try: h=R.OpenKey(R.HKEY_CURRENT_USER,p)
        except OSError: return
        i=0
        while True:
            try: n,v,_=R.EnumValue(h,i); o.append(f'{p} [{n}] = {v}'); i+=1
            except OSError: break
        i=0
        while True:
            try: dump(p+'\\'+R.EnumKey(h,i)); i+=1
            except OSError: break
    for p in (r'Software\Classes\.lsub','Software\\Classes\\'+ID+'.Project',r'Software\Microsoft\Windows\CurrentVersion\Uninstall\\'.rstrip('\\')+'\\'+ID): dump(p)
    try:
        h=R.OpenKey(R.HKEY_CURRENT_USER,r'Software\Microsoft\Windows\Windows Error Reporting\RuntimeExceptionHelperModules'); i=0
        while True:
            n,v,_=R.EnumValue(h,i); i+=1
            if 'Proba' in n: o.append('WER '+n)
    except OSError: pass
    return o
def links():
    import subprocess
    dirs=[os.path.join(RA,r'Microsoft\Windows\Start Menu\Programs')]
    o=subprocess.run(['powershell','-NoProfile','-Command',"[Console]::OutputEncoding=[Text.Encoding]::UTF8;$s=New-Object -ComObject WScript.Shell; @([Environment]::GetFolderPath('Desktop'),[Environment]::GetFolderPath('Programs')) | % { gci $_ -Recurse -Filter *Proba*.lnk } | % { $l=$s.CreateShortcut($_.FullName); \"$($_.FullName) -> $($l.TargetPath) | $($l.WorkingDirectory) | $($l.IconLocation)\" }"],capture_output=True,creationflags=0x08000000)
    return o.stdout.decode('utf8','replace').splitlines()
def status(t):
    print('=====',t); print('файлы:',*tree(ROOT,1)[:60],sep='\n  ') if os.path.exists(ROOT) else print('папки нет'); print('реестр:',*reg(),sep='\n  '); print('ярлыки:',*links(),sep='\n  '); print('процессы:',*procs(),sep='\n  ')
