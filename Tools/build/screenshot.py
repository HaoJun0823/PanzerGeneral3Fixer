# -*- coding: utf-8 -*-
"""无第三方依赖的屏幕截图（ctypes + GDI），保存为 BMP。
用法：python screenshot.py <输出路径.bmp>
"""
import sys, ctypes, struct
from ctypes import wintypes

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32

def grab(path):
    w = user32.GetSystemMetrics(0)
    h = user32.GetSystemMetrics(1)
    hdc = user32.GetDC(0)
    memdc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
    gdi32.SelectObject(memdc, bmp)
    # CAPTUREBLT 包含分层窗口
    gdi32.BitBlt(memdc, 0, 0, w, h, hdc, 0, 0, 0x00C00000 | 0x04000000)

    class BITMAPINFOHEADER(ctypes.Structure):
        _fields_ = [
            ('biSize', wintypes.DWORD), ('biWidth', wintypes.LONG),
            ('biHeight', wintypes.LONG), ('biPlanes', wintypes.WORD),
            ('biBitCount', wintypes.WORD), ('biCompression', wintypes.DWORD),
            ('biSizeImage', wintypes.DWORD), ('biXPelsPerMeter', wintypes.LONG),
            ('biYPelsPerMeter', wintypes.LONG), ('biClrUsed', wintypes.DWORD),
            ('biClrImportant', wintypes.DWORD),
        ]
    bi = BITMAPINFOHEADER()
    bi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.biWidth = w
    bi.biHeight = h
    bi.biPlanes = 1
    bi.biBitCount = 32
    bi.biCompression = 0  # BI_RGB
    stride = ((w * 32 + 31) // 32) * 4
    bi.biSizeImage = stride * h
    buf = ctypes.create_string_buffer(bi.biSizeImage)
    gdi32.GetDIBits(memdc, bmp, 0, h, buf, ctypes.byref(bi), 0)

    # BITMAPFILEHEADER
    fh = struct.pack('<2sIHHI', b'BM', 14 + 40 + bi.biSizeImage, 0, 0, 14 + 40)
    with open(path, 'wb') as f:
        f.write(fh)
        f.write(ctypes.string_at(ctypes.byref(bi), 40))
        f.write(buf.raw)

    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(memdc)
    user32.ReleaseDC(0, hdc)
    print('saved %dx%d -> %s' % (w, h, path))

if __name__ == '__main__':
    grab(sys.argv[1] if len(sys.argv) > 1 else 'screenshot.bmp')
