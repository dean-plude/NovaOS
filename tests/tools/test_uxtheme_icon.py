#!/usr/bin/env python3
"""Exercise DrawThemeIcon image-list dispatch and clipping."""

import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
SOURCE = ROOT / "userland/uxtheme/uxtheme.c"


def function_definition(name):
    text = SOURCE.read_text()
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
                return text[start : end + 1]
    raise AssertionError(f"unterminated function: {name}")


class DrawThemeIconTests(unittest.TestCase):
    def test_validation_clipping_centering_and_image_list_dispatch(self):
        with tempfile.TemporaryDirectory(prefix="uxtheme-icon-") as temp:
            cfile = pathlib.Path(temp) / "test.c"
            binary = pathlib.Path(temp) / "test"
            stubs = r"""
#include <stdint.h>
#include <stddef.h>
#include <wchar.h>
typedef int BOOL; typedef int32_t HRESULT; typedef unsigned DWORD; typedef unsigned UINT;
typedef void *HANDLE; typedef HANDLE HTHEME; typedef void *HDC; typedef void *HMODULE;
typedef struct { int left,top,right,bottom; } RECT;
#define WINAPI
#define UXAPI
#define E_INVALIDARG_ ((HRESULT)0x80070057u)
#define E_HANDLE_ ((HRESULT)0x80070006u)
#define S_OK ((HRESULT)0)
static int defined=1, saved, restored, clipped[4], draw_args[5];
static BOOL painted=1;
static BOOL IsThemePartDefined(HTHEME t,int p,int s) { (void)t;(void)p;(void)s;return defined; }
static HMODULE GetModuleHandleW(const wchar_t *n) { (void)n;return (HMODULE)1; }
static int mock_size(HANDLE il,int *w,int *h) { if(il!=(HANDLE)4)return 0;*w=10;*h=8;return 1; }
static int mock_draw(HANDLE il,int i,HDC dc,int x,int y,UINT style) { (void)dc;draw_args[0]=(int)(uintptr_t)il;draw_args[1]=i;draw_args[2]=x;draw_args[3]=y;draw_args[4]=(int)style;return painted; }
static void *GetProcAddress(HMODULE m,const char *n) { (void)m;if(n[10]=='G')return (void *)mock_size;return (void *)mock_draw; }
static int SaveDC(HDC dc) { (void)dc;return ++saved; }
static int RestoreDC(HDC dc,int i) { (void)dc;(void)i;restored++;return 1; }
static int IntersectClipRect(HDC dc,int l,int t,int r,int b) { (void)dc;clipped[0]=l;clipped[1]=t;clipped[2]=r;clipped[3]=b;return 1; }
"""
            cfile.write_text(stubs + function_definition("DrawThemeIcon") + r"""
int main(void) {
 RECT r={5,7,35,27}; HDC dc=(HDC)3; HANDLE il=(HANDLE)4;
 if (DrawThemeIcon(NULL,dc,1,1,&r,il,2)!=E_INVALIDARG_) return 1;
 if (DrawThemeIcon((HTHEME)1,dc,1,1,&r,il,-1)!=E_INVALIDARG_) return 2;
 if (DrawThemeIcon((HTHEME)1,dc,1,1,&r,il,2)!=S_OK) return 3;
 if (draw_args[0]!=4 || draw_args[1]!=2 || draw_args[2]!=15 || draw_args[3]!=13 || draw_args[4]!=1) return 4;
 if (clipped[0]!=5 || clipped[1]!=7 || clipped[2]!=35 || clipped[3]!=27 || saved!=1 || restored!=1) return 5;
 defined=0; if (DrawThemeIcon((HTHEME)1,dc,1,1,&r,il,2)!=E_HANDLE_) return 6;
 defined=1; painted=0; if (DrawThemeIcon((HTHEME)1,dc,1,1,&r,il,2)!=E_HANDLE_ || restored!=2) return 7;
 return 0;
}
""")
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", str(cfile), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
