import ctypes, ctypes.wintypes as w
dd=ctypes.windll.ddraw; u=ctypes.windll.user32
pdd=ctypes.c_void_p()
print("Create", hex(dd.DirectDrawCreate(None, ctypes.byref(pdd), None)&0xffffffff))
vt_addr=ctypes.cast(pdd, ctypes.POINTER(ctypes.c_void_p))[0]
vt=ctypes.cast(vt_addr, ctypes.POINTER(ctypes.c_void_p))
def fn(idx): return vt[idx]
hwnd=u.CreateWindowExW(0,"STATIC","t",0x10000000,0,0,800,600,None,None,None,None)

SetCoop=ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint)(fn(20))
SetMode=ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint)(fn(21))
RestoreMode=ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p)(fn(19))
Enum=ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, ctypes.c_uint, ctypes.c_void_p, ctypes.c_void_p)(fn(8))

class SD(ctypes.Structure):
    _fields_=[("dwSize",w.DWORD),("dwFlags",w.DWORD),("dwHeight",w.DWORD),("dwWidth",w.DWORD),
              ("lPitch",ctypes.c_long),("dwBackBufferCount",w.DWORD),
              ("patched",ctypes.c_byte*400)]
CB=ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.POINTER(SD), ctypes.c_void_p)
modes=[]
@CB
def cb(sd,ctx):
    a=ctypes.cast(sd, ctypes.POINTER(ctypes.c_ubyte))
    bpp=a[0x6c] | (a[0x6d]<<8)
    modes.append((sd.contents.dwWidth, sd.contents.dwHeight, bpp)); return 1
print("SetCoop 0x413:", hex(SetCoop(pdd, hwnd, 0x413)&0xffffffff))
print("Enum:", hex(Enum(pdd, 0, None, ctypes.cast(cb, ctypes.c_void_p))&0xffffffff))
print("count", len(modes), "has16:", any(m==(800,600,16) for m in modes), "has32:", any(m==(800,600,32) for m in modes))
print("SetMode 800x600x16:", hex(SetMode(pdd,800,600,16,0,0)&0xffffffff))
print("Restore:", hex(RestoreMode(pdd)&0xffffffff))
SetCoop(pdd, hwnd, 8)
