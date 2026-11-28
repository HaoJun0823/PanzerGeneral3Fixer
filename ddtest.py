import ctypes, ctypes.wintypes as w
dd=ctypes.windll.ddraw
u=ctypes.windll.user32
k=ctypes.windll.kernel32
# create a window
hwnd=u.CreateWindowExW(0,"STATIC","t",0x80000000,0,0,800,600,None,None,None,None)
# DirectDrawCreate(NULL,&pdd,NULL)
pdd=ctypes.c_void_p()
hr=dd.DirectDrawCreate(None, ctypes.byref(pdd), None)
print("DirectDrawCreate hr",hex(hr&0xffffffff))
vt=ctypes.cast(pdd, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
def method(idx, restype, *argtypes):
    fp=vt[idx]
    return ctypes.WINFUNCTYPE(restype, ctypes.c_void_p, *argtypes)(fp)
SetCoop=method(20, ctypes.c_long, ctypes.c_void_p, ctypes.c_uint)  # IDirectDraw::SetCooperativeLevel idx 20? 
