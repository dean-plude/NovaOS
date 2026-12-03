#!/usr/bin/env python3
"""Exercise the UXTheme system-property wrappers with a stub typed resolver."""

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
    if start < 0:
        raise AssertionError(f"missing exported function: {name}")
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


class SystemThemePropertyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="uxtheme-sysprops-")
        directory = pathlib.Path(cls.temp.name)
        harness = directory / "sysprops.c"
        cls.binary = directory / "sysprops"
        harness.write_text(
            """#include <stdint.h>
#include <stddef.h>
typedef void *HTHEME;
typedef int BOOL;
typedef int32_t HRESULT;
#define WINAPI
#define UXAPI
#define TRUE 1
#define FALSE 0
#define S_OK ((HRESULT)0)
#define E_POINTER ((HRESULT)0x80004003u)
#define E_FAIL ((HRESULT)0x80004005u)
#define SUCCEEDED(hr) ((HRESULT)(hr) >= 0)
static HTHEME seen_theme;
static int seen_part, seen_state, seen_id;
static HRESULT next_result;
static int next_int;
static BOOL next_bool;
HRESULT UxthemeGetSysInt(HTHEME t, int id, int *out) {
    seen_theme=t; seen_part=0; seen_state=0; seen_id=id;
    if (!out) return E_POINTER;
    if (SUCCEEDED(next_result)) *out=next_int;
    return next_result;
}
HRESULT UxthemeGetSysBool(HTHEME t, int id, BOOL *out) {
    seen_theme=t; seen_part=0; seen_state=0; seen_id=id;
    if (!out) return E_POINTER;
    if (SUCCEEDED(next_result)) *out=next_bool;
    return next_result;
}
"""
            + function_definition("GetThemeSysInt")
            + "\n"
            + function_definition("GetThemeSysBool")
            + "\n"
            + """
int main(void) {
    HTHEME theme=(HTHEME)(uintptr_t)0x1234;
    int value=-99;
    next_result=S_OK; next_int=37;
    if (GetThemeSysInt(theme, 9001, &value) != S_OK || value != 37) return 1;
    if (seen_theme != theme || seen_part != 0 || seen_state != 0 || seen_id != 9001) return 2;
    value=-99; next_result=E_FAIL;
    if (GetThemeSysInt(theme, 9002, &value) != E_FAIL || value != -99) return 3;
    if (GetThemeSysInt(theme, 9003, NULL) != E_POINTER) return 4;
    next_result=S_OK; next_bool=TRUE;
    if (!GetThemeSysBool(theme, 9004)) return 5;
    if (seen_theme != theme || seen_part != 0 || seen_state != 0 || seen_id != 9004) return 6;
    next_result=E_FAIL; next_bool=TRUE;
    if (GetThemeSysBool(theme, 9005)) return 7;
    return 0;
}
"""
        )
        subprocess.run(
            ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", str(harness), "-o", str(cls.binary)],
            check=True,
        )

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def test_system_property_wrappers_delegate_to_typed_resolver(self):
        subprocess.run([str(self.binary)], check=True)


if __name__ == "__main__":
    unittest.main()
