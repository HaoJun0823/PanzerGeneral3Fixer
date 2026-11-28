import ctypes, ctypes.wintypes as w
dd=ctypes.windll.ddraw; u=ctypes.windll.user32; k=ctypes.windll.kernel32
pdd=ctypes.c_void_p()
hr=dd.DirectDrawCreate(None, ctypes.byref(pdd), None)
print("Create",hex(hr&0xffffffff))
vt=ctypes.cast(pdd, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
def M(idx, *args):
    return ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, *[type(a) for a in args])(vt[idx])(pdd, *args)
hwnd=u.CreateWindowExW(0,"STATIC","t",0x10000000,0,0,800,600,None,None,None,None)
print("hwnd",hwnd)
print("SetCoop 0x413 ->", hex(M(20, ctypes.c_void_p(hwnd), ctypes.c_uint(0x413))&0xffffffff))
# enumerate modes for 800x600 16 and 32
class DDSURFACEDESC(ctypes.Structure):
    _fields_=[("dwSize",w.DWORD),("dwFlags",w.DWORD),("dwHeight",w.DWORD),("dwWidth",w.DWORD),
              ("lPitch",ctypes.c_long),("dwBackBufferCount",w.DWORD),("pad",w.DWORD*10),("rest",ctypes.c_byte*128)]
CB=ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.POINTER(DDSURFACEDESC), ctypes.c_void_p)
modes=[]
def cb(sd, ctx):
    d=sd.contents
    bpp=ctypes.cast(sd, ctypes.POINTER(ctypes.c_ubyte))[0x6c] | (ctypes.cast(sd, ctypes.POINTER(ctypes.c_ubyte))[0x6d]<<8)
    modes.append((d.dwWidth, d.dwHeight, bpp)); return 1
f=CB(cb)
print("EnumDisplayModes(0) ->", hex(M(8, ctypes.c_uint(0), ctypes.c_void_p(), ctypes.c_void_p(ctypes.cast(f,ctypes.c_void_p).value))&0xffffffff))
print("modes", len(modes), modes[:6], "...")
print("800x600x16 present:", any(m==(800,600,16) for m in modes), " 32:", any(m==(800,600,32) for m in modes))
print("SetDisplayMode 800x600x16 ->", hex(M(21, ctypes.c_uint(800),ctypes.c_uint(600),ctypes.c_uint(16),ctypes.c_uint(0),ctypes.c_uint(0))&0xffffffff))
print("SetDisplayMode 800x600x32 ->", hex(M(21, ctypes.c_uint(800),ctypes.c_uint(600),ctypes.c_uint(32),ctypes.c_uint(0),ctypes.c_uint(0))&0xffffffff))
M(19)
M(20, ctypes.c_void_p(hwnd), ctypes.c_uint(8))
