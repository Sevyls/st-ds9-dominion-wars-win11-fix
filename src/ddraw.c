/*
 * Dominion Wars compatibility proxy (ddraw.dll)
 *
 * Sits between Star Trek: Deep Space Nine - Dominion Wars (ds9dw.exe) and the real
 * DirectDraw implementation (dgVoodoo2 renamed to dgddraw.dll, or the Windows ddraw.dll)
 * and works around the bugs that keep the game from running on Windows 10/11:
 *
 *  1. TruncateDriverNames - the game copies the DirectDraw driver description/name into
 *     40-byte buffers. Modern names ("NVIDIA GeForce RTX ...\\.\DISPLAY1") are longer, which
 *     produces "Problem with driver enumeration." in an endless loop.
 *  2. Pow2Textures        - the game has a broken code path for non-power-of-two textures. If
 *     the device reports NPOT support, texture creation fails and the game crashes. We
 *     report D3DPTEXTURECAPS_POW2 to keep it on the working path.
 *  3. MouseFix            - the game stores the screen size once at startup and warps the cursor
 *     to size/2 after every WM_MOUSEMOVE, using pos - size/2 as relative movement. When the
 *     stored size does not match the real screen (it is read before the switch to 800x600),
 *     the cursor sticks to the top-left corner. We keep the stored size in sync.
 *  4. DesktopMode         - switches the desktop to a small mode (default 800x600) while the
 *     game runs; Windows restores the previous mode when the process exits.
 *  5. DpiAware            - disables DPI virtualization for the process (4K / scaled desktops).
 *
 * The game executable is NOT modified: it is protected by SecuROM, and patching it makes the
 * protection crash the game.
 *
 * Configuration: ddproxy.ini next to the game executable (section [ddproxy]).
 *
 * Copyright (c) 2026 Michael Auß - MIT License
 */
#define DirectDrawCreate          hidden_DirectDrawCreate
#define DirectDrawCreateClipper   hidden_DirectDrawCreateClipper
#define DirectDrawCreateEx        hidden_DirectDrawCreateEx
#define DirectDrawEnumerateA      hidden_DirectDrawEnumerateA
#define DirectDrawEnumerateW      hidden_DirectDrawEnumerateW
#define DirectDrawEnumerateExA    hidden_DirectDrawEnumerateExA
#define DirectDrawEnumerateExW    hidden_DirectDrawEnumerateExW
#define INITGUID
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#undef DirectDrawCreate
#undef DirectDrawCreateClipper
#undef DirectDrawCreateEx
#undef DirectDrawEnumerateA
#undef DirectDrawEnumerateW
#undef DirectDrawEnumerateExA
#undef DirectDrawEnumerateExW
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

#define PROXY_VERSION "1.0.1"

/* ------------------------------------------------------------------------------------------ */
/* configuration + logging                                                                     */

static struct {
    char backend[MAX_PATH];
    char desktopmode[32];
    int truncate_names, pow2_textures, mouse_fix, dpi_aware, log;
} cfg;

static char gamedir[MAX_PATH];
static char logpath[MAX_PATH];
static CRITICAL_SECTION loglock;

static void lg(const char *fmt, ...)
{
    if (!cfg.log) return;
    EnterCriticalSection(&loglock);
    FILE *f = fopen(logpath, "a");
    if (f) {
        SYSTEMTIME t; GetLocalTime(&t);
        fprintf(f, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
        va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
        fputc('\n', f);
        fclose(f);
    }
    LeaveCriticalSection(&loglock);
}

static void load_config(HMODULE self)
{
    char ini[MAX_PATH];
    GetModuleFileNameA(self, gamedir, MAX_PATH);
    char *s = strrchr(gamedir, '\\'); if (s) s[1] = 0;
    snprintf(ini, sizeof ini, "%sddproxy.ini", gamedir);
    snprintf(logpath, sizeof logpath, "%sddproxy.log", gamedir);

    GetPrivateProfileStringA("ddproxy", "Backend", "dgddraw.dll", cfg.backend, sizeof cfg.backend, ini);
    GetPrivateProfileStringA("ddproxy", "DesktopMode", "800x600", cfg.desktopmode, sizeof cfg.desktopmode, ini);
    cfg.truncate_names = GetPrivateProfileIntA("ddproxy", "TruncateDriverNames", 1, ini);
    cfg.pow2_textures  = GetPrivateProfileIntA("ddproxy", "Pow2Textures", 1, ini);
    cfg.mouse_fix      = GetPrivateProfileIntA("ddproxy", "MouseFix", 1, ini);
    cfg.dpi_aware      = GetPrivateProfileIntA("ddproxy", "DpiAware", 1, ini);
    cfg.log            = GetPrivateProfileIntA("ddproxy", "Log", 1, ini);

    if (cfg.log) { FILE *f = fopen(logpath, "w"); if (f) fclose(f); }   /* fresh log per run */
    lg("ddproxy %s loaded from %s", PROXY_VERSION, gamedir);
    lg("config: Backend=%s DesktopMode=%s TruncateDriverNames=%d Pow2Textures=%d MouseFix=%d DpiAware=%d",
       cfg.backend, cfg.desktopmode, cfg.truncate_names, cfg.pow2_textures, cfg.mouse_fix, cfg.dpi_aware);
}

/* ------------------------------------------------------------------------------------------ */
/* DPI awareness + desktop mode                                                                 */

static void set_dpi_aware(void)
{
    if (!cfg.dpi_aware) return;
    HMODULE u = GetModuleHandleA("user32.dll");
    if (!u) return;
    typedef BOOL (WINAPI *SPDAC)(HANDLE);
    typedef BOOL (WINAPI *SPDA)(void);
    SPDAC a = (SPDAC)GetProcAddress(u, "SetProcessDpiAwarenessContext");
    BOOL ok = a ? a((HANDLE)-4 /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */) : FALSE;
    if (!ok) { SPDA b = (SPDA)GetProcAddress(u, "SetProcessDPIAware"); if (b) ok = b(); }
    lg("DPI aware: %s", ok ? "yes" : "no");
}

static void set_desktop_mode(void)
{
    static int done; if (done) return; done = 1;
    unsigned w, h;
    if (sscanf(cfg.desktopmode, "%ux%u", &w, &h) != 2) { lg("desktop mode unchanged"); return; }

    DEVMODEA cur; memset(&cur, 0, sizeof cur); cur.dmSize = sizeof cur;
    EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &cur);
    lg("desktop: %lux%lu", cur.dmPelsWidth, cur.dmPelsHeight);
    if (cur.dmPelsWidth == w && cur.dmPelsHeight == h) return;

    DEVMODEA dm = cur;
    dm.dmPelsWidth = w; dm.dmPelsHeight = h; dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
    /* CDS_FULLSCREEN: temporary, Windows restores the old mode when the process exits */
    LONG r = ChangeDisplaySettingsA(&dm, CDS_FULLSCREEN);
    lg("desktop -> %ux%u: %s (%ld)", w, h, r == DISP_CHANGE_SUCCESSFUL ? "ok" : "failed", r);
}

/* ------------------------------------------------------------------------------------------ */
/* mouse fix                                                                                    */

/* WM_MOUSEMOVE handler of ds9dw.exe (German 1.04 @ 0x49e52e):
 *   66 A1 <w>        mov  ax, [screen_w]
 *   66 8B 0D <h>     mov  cx, [screen_h]
 *   8A 15 <flags>    mov  dl, [mouse_flags]
 *   66 D1 E8         shr  ax, 1
 *   66 D1 E9         shr  cx, 1
 */
static const unsigned char mm_pat[]  = { 0x66,0xA1,0,0,0,0, 0x66,0x8B,0x0D,0,0,0,0, 0x8A,0x15,0,0,0,0, 0x66,0xD1,0xE8, 0x66,0xD1,0xE9 };
static const unsigned char mm_mask[] = { 1,1,0,0,0,0, 1,1,1,0,0,0,0, 1,1,0,0,0,0, 1,1,1, 1,1,1 };

static unsigned char *find_mouse_code(void)
{
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        unsigned char *p = base + sec->VirtualAddress;
        size_t n = sec->Misc.VirtualSize;
        if (n < sizeof mm_pat) continue;
        for (size_t o = 0; o + sizeof mm_pat <= n; o++) {
            size_t k;
            for (k = 0; k < sizeof mm_pat; k++)
                if (mm_mask[k] && p[o + k] != mm_pat[k]) break;
            if (k == sizeof mm_pat) {
                DWORD w = *(DWORD *)(p + o + 2), h = *(DWORD *)(p + o + 9);
                if (h == w + 2) return p + o;
            }
        }
    }
    return NULL;
}

static DWORD WINAPI mouse_fix_thread(LPVOID unused)
{
    unsigned char *code = NULL;
    for (int i = 0; i < 100 && !code; i++) {      /* code may still be decrypted by SecuROM */
        code = find_mouse_code();
        if (!code) Sleep(100);
    }
    if (!code) { lg("mouse fix: handler not found, disabled"); return 0; }
    volatile short *sw = *(short **)(code + 2), *sh = *(short **)(code + 9);
    lg("mouse fix: handler at %p, screen size at %p/%p", (void *)code, (void *)sw, (void *)sh);

    int logged = 0;
    for (;;) {
        short w = (short)GetSystemMetrics(SM_CXSCREEN), h = (short)GetSystemMetrics(SM_CYSCREEN);
        if (*sw && (*sw != w || *sh != h)) {
            if (logged++ < 5) lg("mouse fix: stored screen size %dx%d -> %dx%d", *sw, *sh, w, h);
            *sw = w; *sh = h;
        }
        Sleep(50);
    }
    return 0;
}

static void start_mouse_fix(void)
{
    static int done; if (done || !cfg.mouse_fix) return; done = 1;
    CloseHandle(CreateThread(NULL, 0, mouse_fix_thread, NULL, 0, NULL));
}

/* ------------------------------------------------------------------------------------------ */
/* backend                                                                                      */

static HMODULE real;

static void init_once(void)
{
    static int done; if (done) return; done = 1;
    set_desktop_mode();
    start_mouse_fix();

    char p[MAX_PATH];
    if (!_stricmp(cfg.backend, "system")) {
        GetSystemDirectoryA(p, MAX_PATH); strcat(p, "\\ddraw.dll");
    } else {
        snprintf(p, sizeof p, "%s%s", gamedir, cfg.backend);
    }
    real = LoadLibraryA(p);
    lg("backend %s: %s", p, real ? "loaded" : "NOT FOUND");
    if (!real) {
        GetSystemDirectoryA(p, MAX_PATH); strcat(p, "\\ddraw.dll");
        real = LoadLibraryA(p);
        lg("fallback backend %s: %s", p, real ? "loaded" : "NOT FOUND");
    }
}

static FARPROC getreal(const char *name)
{
    init_once();
    return real ? GetProcAddress(real, name) : NULL;
}

/* ------------------------------------------------------------------------------------------ */
/* 1. driver name truncation                                                                    */

typedef BOOL (WINAPI *ENUMCB)(GUID *, LPSTR, LPSTR, LPVOID);
typedef BOOL (WINAPI *ENUMCBEX)(GUID *, LPSTR, LPSTR, LPVOID, HMONITOR);
struct enumctx { void *cb; LPVOID user; };

static void trunc39(char *dst, const char *src)
{
    if (!src) { dst[0] = 0; return; }
    strncpy(dst, src, 39); dst[39] = 0;
}

static BOOL WINAPI enum_cb_ex(GUID *g, LPSTR desc, LPSTR name, LPVOID c, HMONITOR m)
{
    struct enumctx *x = c; char d[40], n[40];
    lg("DirectDraw driver: '%s' / '%s'", desc ? desc : "", name ? name : "");
    trunc39(d, desc); trunc39(n, name);
    return ((ENUMCBEX)x->cb)(g, d, n, x->user, m);
}

static BOOL WINAPI enum_cb(GUID *g, LPSTR desc, LPSTR name, LPVOID c)
{
    struct enumctx *x = c; char d[40], n[40];
    trunc39(d, desc); trunc39(n, name);
    return ((ENUMCB)x->cb)(g, d, n, x->user);
}

/* ------------------------------------------------------------------------------------------ */
/* 2. hide non-power-of-two texture support                                                     */

static void fix_desc(LPD3DDEVICEDESC d)
{
    if (!d) return;
    if (d->dwSize < offsetof(D3DDEVICEDESC, dpcTriCaps) + sizeof(D3DPRIMCAPS)) return;
    if (d->dwSize < offsetof(D3DDEVICEDESC, dpcLineCaps) + sizeof(D3DPRIMCAPS)) return;
    d->dpcTriCaps.dwTextureCaps  |=  D3DPTEXTURECAPS_POW2;
    d->dpcTriCaps.dwTextureCaps  &= ~D3DPTEXTURECAPS_NONPOW2CONDITIONAL;
    d->dpcLineCaps.dwTextureCaps |=  D3DPTEXTURECAPS_POW2;
    d->dpcLineCaps.dwTextureCaps &= ~D3DPTEXTURECAPS_NONPOW2CONDITIONAL;
}

static void patch_slot(void **vt, int slot, void *fn, void **orig)
{
    if (vt[slot] == fn) return;
    DWORD old;
    VirtualProtect(&vt[slot], sizeof(void *), PAGE_EXECUTE_READWRITE, &old);
    *orig = vt[slot];
    vt[slot] = fn;
    VirtualProtect(&vt[slot], sizeof(void *), old, &old);
}

typedef HRESULT (WINAPI *QI_T)(void *, REFIID, void **);
typedef HRESULT (WINAPI *ENUMDEV_T)(void *, LPD3DENUMDEVICESCALLBACK, LPVOID);
typedef HRESULT (WINAPI *FINDDEV_T)(void *, LPD3DFINDDEVICESEARCH, LPD3DFINDDEVICERESULT);
typedef HRESULT (WINAPI *GETCAPS_T)(void *, LPD3DDEVICEDESC, LPD3DDEVICEDESC);
typedef HRESULT (WINAPI *CREATE3_T)(void *, REFCLSID, void *, void **, void *);
typedef HRESULT (WINAPI *CREATE2_T)(void *, REFCLSID, void *, void **);

static ENUMDEV_T o_enum3, o_enum2, o_enum1;
static FINDDEV_T o_find3, o_find2, o_find1;
static GETCAPS_T o_caps3, o_caps2;
static CREATE3_T o_create3;
static CREATE2_T o_create2;

struct d3dctx { LPD3DENUMDEVICESCALLBACK cb; LPVOID user; };

static HRESULT CALLBACK enumdev_cb(GUID *g, LPSTR desc, LPSTR name, LPD3DDEVICEDESC hal, LPD3DDEVICEDESC hel, LPVOID c)
{
    struct d3dctx *x = c;
    D3DDEVICEDESC h1, h2; LPD3DDEVICEDESC p1 = hal, p2 = hel;
    if (hal) { memset(&h1, 0, sizeof h1); memcpy(&h1, hal, hal->dwSize < sizeof h1 ? hal->dwSize : sizeof h1); fix_desc(&h1); p1 = &h1; }
    if (hel) { memset(&h2, 0, sizeof h2); memcpy(&h2, hel, hel->dwSize < sizeof h2 ? hel->dwSize : sizeof h2); fix_desc(&h2); p2 = &h2; }
    return x->cb(g, desc, name, p1, p2, x->user);
}

#define ENUM_HOOK(n, o) static HRESULT WINAPI n(void *s, LPD3DENUMDEVICESCALLBACK cb, LPVOID u) \
    { struct d3dctx x = { cb, u }; return o(s, enumdev_cb, &x); }
#define FIND_HOOK(n, o) static HRESULT WINAPI n(void *s, LPD3DFINDDEVICESEARCH a, LPD3DFINDDEVICERESULT r) \
    { HRESULT hr = o(s, a, r); if (SUCCEEDED(hr) && r) { fix_desc(&r->ddHwDesc); fix_desc(&r->ddSwDesc); } return hr; }
#define CAPS_HOOK(n, o) static HRESULT WINAPI n(void *s, LPD3DDEVICEDESC a, LPD3DDEVICEDESC b) \
    { HRESULT hr = o(s, a, b); if (SUCCEEDED(hr)) { fix_desc(a); fix_desc(b); } return hr; }
ENUM_HOOK(h_enum3, o_enum3) ENUM_HOOK(h_enum2, o_enum2) ENUM_HOOK(h_enum1, o_enum1)
FIND_HOOK(h_find3, o_find3) FIND_HOOK(h_find2, o_find2) FIND_HOOK(h_find1, o_find1)
CAPS_HOOK(h_caps3, o_caps3) CAPS_HOOK(h_caps2, o_caps2)

/* IDirect3D3::CreateDevice -> hook IDirect3DDevice3::GetCaps (slot 3) */
static HRESULT WINAPI h_create3(void *s, REFCLSID c, void *surf, void **dev, void *unk)
{
    HRESULT hr = o_create3(s, c, surf, dev, unk);
    if (SUCCEEDED(hr) && dev && *dev) patch_slot(*(void ***)*dev, 3, h_caps3, (void **)&o_caps3);
    return hr;
}
static HRESULT WINAPI h_create2(void *s, REFCLSID c, void *surf, void **dev)
{
    HRESULT hr = o_create2(s, c, surf, dev);
    if (SUCCEEDED(hr) && dev && *dev) patch_slot(*(void ***)*dev, 3, h_caps2, (void **)&o_caps2);
    return hr;
}

/* QueryInterface hook on every DirectDraw object: catch the Direct3D interfaces */
#define MAXVT 16
static struct { void **vt; QI_T orig; } qitab[MAXVT];
static int nqi;
static void hook_qi(void *obj);

static HRESULT WINAPI h_qi(void *self, REFIID riid, void **out)
{
    void **vt = *(void ***)self; QI_T o = NULL;
    for (int i = 0; i < nqi; i++) if (qitab[i].vt == vt) { o = qitab[i].orig; break; }
    if (!o) return E_NOINTERFACE;
    HRESULT hr = o(self, riid, out);
    if (SUCCEEDED(hr) && out && *out) {
        void **v = *(void ***)*out;
        if (IsEqualGUID(riid, &IID_IDirect3D3)) {
            patch_slot(v, 3, h_enum3, (void **)&o_enum3);
            patch_slot(v, 7, h_find3, (void **)&o_find3);
            patch_slot(v, 8, h_create3, (void **)&o_create3);
        } else if (IsEqualGUID(riid, &IID_IDirect3D2)) {
            patch_slot(v, 3, h_enum2, (void **)&o_enum2);
            patch_slot(v, 7, h_find2, (void **)&o_find2);
            patch_slot(v, 8, h_create2, (void **)&o_create2);
        } else if (IsEqualGUID(riid, &IID_IDirect3D)) {
            patch_slot(v, 4, h_enum1, (void **)&o_enum1);
            patch_slot(v, 8, h_find1, (void **)&o_find1);
        }
        hook_qi(*out);
    }
    return hr;
}

static void hook_qi(void *obj)
{
    if (!cfg.pow2_textures) return;
    void **vt = *(void ***)obj;
    for (int i = 0; i < nqi; i++) if (qitab[i].vt == vt) return;
    if (vt[0] == (void *)h_qi || nqi >= MAXVT) return;
    qitab[nqi].vt = vt;
    patch_slot(vt, 0, h_qi, (void **)&qitab[nqi].orig);
    nqi++;
}

/* ------------------------------------------------------------------------------------------ */
/* exports                                                                                      */

HRESULT WINAPI DirectDrawEnumerateExA(ENUMCBEX cb, LPVOID user, DWORD flags)
{
    typedef HRESULT (WINAPI *T)(ENUMCBEX, LPVOID, DWORD);
    T r = (T)getreal("DirectDrawEnumerateExA");
    if (!r) return E_FAIL;
    if (!cfg.truncate_names) return r(cb, user, flags);
    struct enumctx x = { (void *)cb, user };
    return r(enum_cb_ex, &x, flags);
}

HRESULT WINAPI DirectDrawEnumerateA(ENUMCB cb, LPVOID user)
{
    typedef HRESULT (WINAPI *T)(ENUMCB, LPVOID);
    T r = (T)getreal("DirectDrawEnumerateA");
    if (!r) return E_FAIL;
    if (!cfg.truncate_names) return r(cb, user);
    struct enumctx x = { (void *)cb, user };
    return r(enum_cb, &x);
}

HRESULT WINAPI DirectDrawCreate(GUID *g, void **o, IUnknown *u)
{
    typedef HRESULT (WINAPI *T)(GUID *, void **, IUnknown *);
    T r = (T)getreal("DirectDrawCreate");
    HRESULT hr = r ? r(g, o, u) : E_FAIL;
    if (SUCCEEDED(hr) && o && *o) hook_qi(*o);
    return hr;
}

HRESULT WINAPI DirectDrawCreateEx(GUID *g, void **o, REFIID i, IUnknown *u)
{
    typedef HRESULT (WINAPI *T)(GUID *, void **, REFIID, IUnknown *);
    T r = (T)getreal("DirectDrawCreateEx");
    HRESULT hr = r ? r(g, o, i, u) : E_FAIL;
    if (SUCCEEDED(hr) && o && *o) hook_qi(*o);
    return hr;
}

#define FWD(name, args, call) \
    HRESULT WINAPI name args { typedef HRESULT (WINAPI *T) args; T r = (T)getreal(#name); return r ? r call : E_FAIL; }
FWD(DirectDrawCreateClipper, (DWORD f, void **o, IUnknown *u), (f, o, u))
FWD(DirectDrawEnumerateW, (void *f, LPVOID u), (f, u))
FWD(DirectDrawEnumerateExW, (void *f, LPVOID u, DWORD fl), (f, u, fl))
FWD(DllGetClassObject, (REFCLSID c, REFIID i, void **o), (c, i, o))
FWD(DllCanUnloadNow, (void), ())
FWD(D3DParseUnknownCommand, (void *a, void **b), (a, b))
FWD(CompleteCreateSysmemSurface, (void *a), (a))
FWD(DDInternalLock, (void *a, void *b), (a, b))
FWD(DDInternalUnlock, (void *a), (a))
void WINAPI AcquireDDThreadLock(void) { FARPROC r = getreal("AcquireDDThreadLock"); if (r) ((void (WINAPI *)(void))r)(); }
void WINAPI ReleaseDDThreadLock(void) { FARPROC r = getreal("ReleaseDDThreadLock"); if (r) ((void (WINAPI *)(void))r)(); }

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        InitializeCriticalSection(&loglock);
        load_config(h);
        set_dpi_aware();       /* must happen before the game creates its window */
    }
    return TRUE;
}
