import ctypes, ctypes.wintypes as w
# Full DDSURFACEDESC struct per ddraw.h (size 108/0x6c? actual DDSURFACEDESC is 108 bytes)
dd=ctypes.windll.ddraw; u=ctypes.windll.user32
pdd=ctypes.c_void_p()
dd.DirectDrawCreate(None, ctypes.byref(pdd), None)
vt=ctypes.cast(ctypes.cast(pdd, ctypes.POINTER(ctypes.c_void_p))[0], ctypes.POINTER(ctypes.c_void_p))
hwnd=u.CreateWindowExW(0,"STATIC","t",0x10000000,0,0,800,600,None,None,None,None)
SetCoop=ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint)(vt[20])
Enum=ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, ctypes.c_uint, ctypes.c_void_p, ctypes.c_void_p)(vt[8])
# DDSURFACEDESC: size 108
buf=ctypes.create_string_buffer(108+256)
class SD(ctypes.Structure):
    _pack_=1
    _fields_=[("dwSize",w.DWORD),("dwFlags",w.DWORD),("dwHeight",w.DWORD),("dwWidth",w.DWORD),
              ("u1",w.DWORD),("u2",w.DWORD),("u3",w.DWORD),("u4",w.DWORD),
              ("ddpfPixelFormat",ctypes.c_byte*64),("rest",ctypes.c_byte*72)]
CB=ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, ctypes.c_void_p)
modes=[]
@CB
def cb(sd,ctx):
    d=ctypes.cast(sd, ctypes.POINTER(w.DWORD))
    h=d[2]; wd=d[3]
    # DDPIXELFORMAT starts at offset 76 (0x4c): dwSize,dwFlags,dwFourCC,dwRGBBitCount
    pf=ctypes.cast(sd, ctypes.POINTER(ctypes.c_ubyte))
    bpp=pf[76+12] | (pf[76+13]<<8)
    modes.append((wd,h,bpp)); return 1
SetCoop(pdd, hwnd, 0x413)
hr=Enum(pdd, 0, None, ctypes.cast(cb, ctypes.c_void_p))
print("Enum hr", hex(hr&0xffffffff), "count", len(modes))
print("has 800x600x16:", (800,600,16) in modes, " has 800x600x32:", (800,600,32) in modes)
print(modes[:8])
SetCoop(pdd, hwnd, 8)
