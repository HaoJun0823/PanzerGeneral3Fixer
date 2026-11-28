import ctypes
dd=ctypes.windll.ddraw; u=ctypes.windll.user32
pdd=ctypes.c_void_p()
hr=dd.DirectDrawCreate(None, ctypes.byref(pdd), None)
vt=ctypes.cast(ctypes.cast(pdd, ctypes.POINTER(ctypes.c_void_p))[0], ctypes.POINTER(ctypes.c_void_p))
hwnd=u.CreateWindowExW(0,"STATIC","t",0x10000000,0,0,800,600,None,None,None,None)
SetCoop=ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint)(vt[20])
SetMode=ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint)(vt[21])
Restore=ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p)(vt[19])
print("Create",hex(hr&0xffffffff))
print("Coop 0x413",hex(SetCoop(pdd,hwnd,0x413)&0xffffffff))
for bpp in (16,32):
    print(f"SetDisplayMode 800x600x{bpp}",hex(SetMode(pdd,800,600,bpp,0,0)&0xffffffff))
print("Restore",hex(Restore(pdd)&0xffffffff))
print("Coop release",hex(SetCoop(pdd,hwnd,8)&0xffffffff))
