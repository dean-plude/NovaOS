#!/usr/bin/env python3
"""Exercise DrawThemeParentBackgroundEx's geometry and dispatch contract."""

import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
SOURCE = ROOT / "userland/uxtheme/uxtheme.c"


def definitions(*names):
    text = SOURCE.read_text()
    result = []
    for name in names:
        symbol = text.index(f"{name}(")
        start = text.rfind("UXAPI ", 0, symbol)
        opening = text.index("{", start)
        depth = 0
        for end in range(opening, len(text)):
            if text[end] == "{":
                depth += 1
            elif text[end] == "}":
                depth -= 1
                if depth == 0:
                    result.append(text[start : end + 1])
                    break
        else:
            raise AssertionError(f"unterminated function: {name}")
    return "\n".join(result)


class ParentBackgroundTests(unittest.TestCase):
    def test_clipping_flags_dispatch_and_dc_restore(self):
        with tempfile.TemporaryDirectory(prefix="uxtheme-parentbg-") as temp:
            cfile = pathlib.Path(temp) / "test.c"
            binary = pathlib.Path(temp) / "test"
            stubs = r"""
#include <stdint.h>
#include <stddef.h>
typedef int32_t HRESULT; typedef unsigned DWORD; typedef void *HWND; typedef void *HDC;
typedef void *HBRUSH; typedef intptr_t LPARAM; typedef uintptr_t WPARAM; typedef intptr_t LRESULT;
typedef struct { int left, top, right, bottom; } RECT;
typedef struct { int x,y; } POINT;
#define WINAPI
#define UXAPI
#define E_INVALIDARG_ ((HRESULT)0x80070057u)
#define E_HANDLE_ ((HRESULT)0x80070006u)
#define S_FALSE ((HRESULT)1)
#define S_OK ((HRESULT)0)
#define DTPB_WINDOWDC_ 1u
#define DTPB_USECTLCOLORSTATIC_ 2u
#define DTPB_USEERASEBKGND_ 4u
#define COLOR_BTNFACE 15
#define WM_CTLCOLORSTATIC 0x138
#define WM_ERASEBKGND 0x14
#define WM_PRINTCLIENT 0x318
#define PRF_CLIENT_ 4
static HWND parent=(HWND)2; static int calls[3], clip[4], saved, restored, offsetx, offsety;
static HWND GetParent(HWND w) { return w==(HWND)1 ? parent : 0; }
static int GetClientRect(HWND w, RECT *r) { (void)w; *r=(RECT){0,0,100,60}; return 1; }
static int GetWindowRect(HWND w, RECT *r) { (void)w; *r=(RECT){10,20,110,80}; return 1; }
static int SaveDC(HDC d) { (void)d; return ++saved; }
static int RestoreDC(HDC d,int n) { (void)d;(void)n; restored++;return 1; }
static int IntersectClipRect(HDC d,int l,int t,int r,int b) { (void)d;clip[0]=l;clip[1]=t;clip[2]=r;clip[3]=b;return 1; }
static int MapWindowPoints(HWND a,HWND b,POINT *p,unsigned n) { (void)n; if (!a && b==parent) {p->x-=4;p->y-=8;} else {p->x=30;p->y=40;} return 1; }
static int OffsetViewportOrgEx(HDC d,int x,int y,POINT *old) { (void)d;offsetx=x;offsety=y;if(old)*old=(POINT){0,0};return 1; }
static int SetViewportOrgEx(HDC d,int x,int y,POINT *old) { (void)d;(void)x;(void)y;(void)old;return 1; }
static HBRUSH GetSysColorBrush(int id) { (void)id;return (HBRUSH)4; }
static int FillRect(HDC d,const RECT *r,HBRUSH b) { (void)d;(void)r;(void)b;return 1; }
static LRESULT SendMessageW(HWND w,unsigned m,WPARAM wp,LPARAM lp) { (void)w;(void)wp;(void)lp;calls[m==WM_CTLCOLORSTATIC?0:m==WM_ERASEBKGND?1:2]++;return m==WM_PRINTCLIENT?1:0; }
"""
            cfile.write_text(stubs + definitions("DrawThemeParentBackgroundEx", "DrawThemeParentBackground") + r"""
int main(void) {
 RECT r={3,4,23,24};
 if (DrawThemeParentBackground((HWND)1,(HDC)3,&r)!=S_OK) return 1;
 if (clip[0]!=3 || clip[1]!=4 || clip[2]!=23 || clip[3]!=24) return 2;
 if (calls[1]!=1 || calls[2]!=1 || restored!=1 || offsetx!=-30 || offsety!=-40) return 3;
 if (DrawThemeParentBackgroundEx((HWND)1,(HDC)3,8,&r)!=E_INVALIDARG_) return 4;
 if (DrawThemeParentBackgroundEx((HWND)1,(HDC)3,2,&r)!=S_OK || calls[0]!=1) return 5;
 if (DrawThemeParentBackgroundEx((HWND)1,(HDC)3,4,&r)!=S_OK || calls[1]!=2) return 6;
 if (DrawThemeParentBackgroundEx((HWND)1,(HDC)3,1,&r)!=S_OK || offsetx!=-6 || offsety!=-12 ||
     clip[0]!=23 || clip[1]!=24 || clip[2]!=43 || clip[3]!=44) return 7;
 return 0;
}
""")
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", str(cfile), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
