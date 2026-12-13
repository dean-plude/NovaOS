/* dxtest.exe — the DirectX End-User Runtimes (June 2010), as the App Store
 * installs them (its DXSETUP.exe /silent puts the libraries in the system
 * folders), used the way an older game uses them: loaded by name, as a
 * 64-bit program from System32 and as a 32-bit one from SysWOW64.
 *
 *   D3DX 9 (d3dx9_43.dll): its matrix and vector maths, its shader
 *     assembler and its HLSL compiler (a vertex shader with one constant,
 *     which its constant table lists), none of which needs a device;
 *   D3DCompiler 43 (d3dcompiler_43.dll): the same shader for vs_4_0, as a
 *     DXBC blob;
 * and, printed but not checked yet, what D3DX 10 and 11, XInput 1.3 and
 * XAudio2 2.7 answer once installed. */
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <objbase.h>

static int pass, fail;
#define CHECK(what, cond) do { if (cond) pass++; else { fail++; printf("FAIL: %s (line %d)\n", what, __LINE__); } } while (0)

typedef struct { float m[4][4]; } Matrix;
typedef struct { float x, y, z; } Vec3;

/* ID3DXBuffer and ID3DBlob: the same five methods */
typedef struct Buffer { struct {
    HRESULT (WINAPI *QueryInterface)(struct Buffer *, const GUID *, void **);
    ULONG (WINAPI *AddRef)(struct Buffer *);
    ULONG (WINAPI *Release)(struct Buffer *);
    void *(WINAPI *GetBufferPointer)(struct Buffer *);
    SIZE_T (WINAPI *GetBufferSize)(struct Buffer *);
} *vtbl; } Buffer;

typedef struct { const char *Creator; DWORD Version; UINT Constants; } TableDesc;
typedef struct Table { struct {
    HRESULT (WINAPI *QueryInterface)(struct Table *, const GUID *, void **);
    ULONG (WINAPI *AddRef)(struct Table *);
    ULONG (WINAPI *Release)(struct Table *);
    void *(WINAPI *GetBufferPointer)(struct Table *);
    SIZE_T (WINAPI *GetBufferSize)(struct Table *);
    HRESULT (WINAPI *GetDesc)(struct Table *, TableDesc *);
} *vtbl; } Table;

typedef Matrix *(WINAPI *MatMul)(Matrix *, const Matrix *, const Matrix *);
typedef Matrix *(WINAPI *MatRotY)(Matrix *, float);
typedef Matrix *(WINAPI *MatTrans)(Matrix *, float, float, float);
typedef Vec3 *(WINAPI *VecXform)(Vec3 *, const Vec3 *, const Matrix *);
typedef HRESULT (WINAPI *Assemble)(const char *, UINT, const void *, void *, DWORD, Buffer **, Buffer **);
typedef HRESULT (WINAPI *Compile9)(const char *, UINT, const void *, void *, const char *, const char *, DWORD,
                                   Buffer **, Buffer **, Table **);
typedef HRESULT (WINAPI *Compile)(const void *, SIZE_T, const char *, const void *, void *, const char *, const char *,
                                  UINT, UINT, Buffer **, Buffer **);
typedef HRESULT (WINAPI *CheckVersion)(UINT, UINT);

static const char HLSL9[] =                             /* (Direct3D 9's output semantic) */
    "float4x4 world;\n"
    "float4 main(float4 pos : POSITION) : POSITION { return mul(pos, world); }\n";
static const char HLSL[] =
    "float4x4 world;\n"
    "float4 main(float4 pos : POSITION) : SV_POSITION { return mul(pos, world); }\n";
static const char ASM[] =
    "vs_2_0\n"
    "dcl_position v0\n"
    "mov oPos, v0\n";

static int near(float a, float b) { float d = a - b; return d < 0.001f && d > -0.001f; }

/* A library from the system folder (SysWOW64 in a 32-bit process), and where it came from */
static HMODULE load(const char *name, int must)
{
    char path[MAX_PATH], sys[MAX_PATH];
    HMODULE m = LoadLibraryA(name);
    if (!m) {
        printf("%s: not loaded (error %lu)\n", name, (unsigned long)GetLastError());
        if (must) CHECK(name, 0);
        return NULL;
    }
    GetModuleFileNameA(m, path, MAX_PATH);
    UINT n = GetSystemDirectoryA(sys, MAX_PATH);
    printf("%s: %s\n", name, path);
    char dir[MAX_PATH];
    lstrcpynA(dir, path, MAX_PATH);
    char *slash = strrchr(dir, '\\');
    if (slash) *slash = 0;
    if (must) CHECK("from the system folder", n && slash && !lstrcmpiA(dir, sys));
    return m;
}

static void d3dx9(HMODULE m)
{
    MatMul mul = (MatMul)GetProcAddress(m, "D3DXMatrixMultiply");
    MatRotY roty = (MatRotY)GetProcAddress(m, "D3DXMatrixRotationY");
    MatTrans trans = (MatTrans)GetProcAddress(m, "D3DXMatrixTranslation");
    VecXform xform = (VecXform)GetProcAddress(m, "D3DXVec3TransformCoord");
    Assemble assemble = (Assemble)GetProcAddress(m, "D3DXAssembleShader");
    Compile9 compile = (Compile9)GetProcAddress(m, "D3DXCompileShader");
    CHECK("D3DX 9 exports", mul && roty && trans && xform && assemble && compile);
    if (!(mul && roty && trans && xform && assemble && compile)) return;

    /* a quarter turn about Y, then a move along X: (1, 0, 0) -> (0, 0, -1) -> (4, 0, -1) */
    Matrix r, t, rt;
    roty(&r, 1.57079633f);
    trans(&t, 4.0f, 0.0f, 0.0f);
    CHECK("D3DXMatrixMultiply returns its output", mul(&rt, &r, &t) == &rt);
    Vec3 v = { 1, 0, 0 }, out = { 9, 9, 9 };
    xform(&out, &v, &rt);
    printf("D3DX 9: (1, 0, 0) -> (%.3f, %.3f, %.3f)\n", out.x, out.y, out.z);
    CHECK("D3DXVec3TransformCoord", near(out.x, 4) && near(out.y, 0) && near(out.z, -1));

    Buffer *code = NULL, *errors = NULL;
    HRESULT hr = assemble(ASM, sizeof ASM - 1, NULL, NULL, 0, &code, &errors);
    printf("D3DXAssembleShader: %08lx, %lu bytes\n", (unsigned long)hr,
           code ? (unsigned long)code->vtbl->GetBufferSize(code) : 0ul);
    if (errors) { printf("  %s\n", (char *)errors->vtbl->GetBufferPointer(errors)); errors->vtbl->Release(errors); }
    CHECK("D3DXAssembleShader", hr == S_OK && code && code->vtbl->GetBufferSize(code) >= 8 &&
                                *(DWORD *)code->vtbl->GetBufferPointer(code) == 0xFFFE0200);   /* vs_2_0 */
    if (code) code->vtbl->Release(code);

    code = errors = NULL;
    Table *table = NULL;
    hr = compile(HLSL9, sizeof HLSL9 - 1, NULL, NULL, "main", "vs_2_0", 0, &code, &errors, &table);
    printf("D3DXCompileShader: %08lx, %lu bytes\n", (unsigned long)hr,
           code ? (unsigned long)code->vtbl->GetBufferSize(code) : 0ul);
    if (errors) { printf("  %s\n", (char *)errors->vtbl->GetBufferPointer(errors)); errors->vtbl->Release(errors); }
    CHECK("D3DXCompileShader", hr == S_OK && code && code->vtbl->GetBufferSize(code) >= 8 &&
                               *(DWORD *)code->vtbl->GetBufferPointer(code) == 0xFFFE0200);
    if (table) {
        TableDesc d = { 0 };
        hr = table->vtbl->GetDesc(table, &d);
        printf("  constant table: %08lx, %u constant(s), by %s\n", (unsigned long)hr, d.Constants,
               d.Creator ? d.Creator : "?");
        CHECK("its constant table lists world", hr == S_OK && d.Constants == 1);
        table->vtbl->Release(table);
    } else CHECK("a constant table", 0);
    if (code) code->vtbl->Release(code);
}

static void d3dcompiler(HMODULE m)
{
    Compile compile = (Compile)GetProcAddress(m, "D3DCompile");
    CHECK("D3DCompile", compile != NULL);
    if (!compile) return;
    Buffer *code = NULL, *errors = NULL;
    HRESULT hr = compile(HLSL, sizeof HLSL - 1, "dxtest", NULL, NULL, "main", "vs_4_0", 0, 0, &code, &errors);
    printf("D3DCompile (vs_4_0): %08lx, %lu bytes\n", (unsigned long)hr,
           code ? (unsigned long)code->vtbl->GetBufferSize(code) : 0ul);
    if (errors) { printf("  %s\n", (char *)errors->vtbl->GetBufferPointer(errors)); errors->vtbl->Release(errors); }
    CHECK("D3DCompile: a DXBC blob", hr == S_OK && code && code->vtbl->GetBufferSize(code) > 32 &&
                                     !memcmp(code->vtbl->GetBufferPointer(code), "DXBC", 4));
    if (code) code->vtbl->Release(code);
}

/* XAudio2 2.7 (a COM class DXSETUP registers) */
static const GUID CLSID_XAudio2_27 = { 0x5a508685, 0xa254, 0x4fba, { 0x9b, 0x82, 0x9a, 0x24, 0xb0, 0x03, 0x06, 0xaf } };
static const GUID IID_IXAudio2_27 = { 0x8bcf1f58, 0x9fe7, 0x4583, { 0x8a, 0xc6, 0xe2, 0xad, 0xc4, 0x65, 0xc8, 0xbb } };
typedef struct XAudio2 { struct {
    HRESULT (WINAPI *QueryInterface)(struct XAudio2 *, const GUID *, void **);
    ULONG (WINAPI *AddRef)(struct XAudio2 *);
    ULONG (WINAPI *Release)(struct XAudio2 *);
    HRESULT (WINAPI *GetDeviceCount)(struct XAudio2 *, UINT *);
    void *details;
    HRESULT (WINAPI *Initialize)(struct XAudio2 *, UINT, UINT);
} *vtbl; } XAudio2;

static void others(void)
{
    HMODULE m = load("d3dx10_43.dll", 0);
    CheckVersion check = m ? (CheckVersion)GetProcAddress(m, "D3DX10CheckVersion") : NULL;
    if (check) printf("D3DX10CheckVersion(29, 43): %08lx\n", (unsigned long)check(29, 43));
    m = load("d3dx11_43.dll", 0);
    check = m ? (CheckVersion)GetProcAddress(m, "D3DX11CheckVersion") : NULL;
    if (check) printf("D3DX11CheckVersion(7, 43): %08lx\n", (unsigned long)check(7, 43));

    m = load("xinput1_3.dll", 0);
    DWORD (WINAPI *state)(DWORD, void *) = m ? (DWORD (WINAPI *)(DWORD, void *))GetProcAddress(m, "XInputGetState") : NULL;
    if (state) {
        BYTE s[16] = { 0 };
        printf("XInputGetState(0): %lu\n", (unsigned long)state(0, s));
    }

    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    XAudio2 *x = NULL;
    HRESULT made = CoCreateInstance(&CLSID_XAudio2_27, NULL, CLSCTX_INPROC_SERVER, &IID_IXAudio2_27, (void **)&x);
    printf("XAudio2 2.7: CoCreateInstance %08lx\n", (unsigned long)made);
    if (made == S_OK && x) {
        UINT n = 0;
        HRESULT init = x->vtbl->Initialize(x, 0, 1);
        HRESULT count = x->vtbl->GetDeviceCount(x, &n);
        printf("  Initialize %08lx, GetDeviceCount %08lx: %u device(s)\n", (unsigned long)init, (unsigned long)count, n);
        x->vtbl->Release(x);
    }
    if (SUCCEEDED(hr)) CoUninitialize();
}

int main(void)
{
    printf("dxtest: a %d-bit program\n", (int)sizeof(void *) * 8);
    HMODULE m = load("d3dx9_43.dll", 1);
    if (m) d3dx9(m);
    m = load("d3dcompiler_43.dll", 1);
    if (m) d3dcompiler(m);
    others();
    printf("dxtest: %d passed, %d failed\n", pass, fail);
    return fail ? 1 : 0;
}
