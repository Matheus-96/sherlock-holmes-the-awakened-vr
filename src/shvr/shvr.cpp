// Plugin so de log (#17): hooks de camera e Present, sem alterar o comportamento do jogo.
// Enderecos validos apenas para o game.exe de SHA-1 kExeSha1 (docs/00-descoberta.md).
#include <windows.h>
#include <wincrypt.h>
#include <d3d9.h>
#include <intrin.h>
#include <share.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <MinHook.h>

namespace {

const char kExeSha1[] = "68cd30df543a5003809605e7108e17e3594459da";

// ---------------------------------------------------------------- log
CRITICAL_SECTION g_logLock;
FILE* g_log = nullptr;

void Log(const char* fmt, ...) {
    if (!g_log) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    EnterCriticalSection(&g_logLock);
    fprintf(g_log, "%02u:%02u:%02u.%03u [%5lu] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
            GetCurrentThreadId());
    va_list a;
    va_start(a, fmt);
    vfprintf(g_log, fmt, a);
    va_end(a);
    fputc('\n', g_log);
    fflush(g_log);
    LeaveCriticalSection(&g_logLock);
}

void OpenLog(HMODULE self) {
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(self, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    char* dot = strrchr(path, '.');
    if (!dot || dot + 5 > path + MAX_PATH) return;
    strcpy_s(dot, path + MAX_PATH - dot, ".log");
    g_log = _fsopen(path, "w", _SH_DENYWR);
}

// ---------------------------------------------------------------- contadores
enum Counter {
    kPresentDevice,
    kPresentChain,
    kReset,
    kSetView,
    kSetProj,
    kSetWorld,
    kSetVsConst,
    kCamSet,
    kCamApply,
    kRenderScene,
    kCounters
};
const char* const kCounterNames[kCounters] = {
    "PresentDev", "PresentChain", "Reset",   "SetView",  "SetProj",
    "SetWorld",   "VsConstF",     "CamSet", "CamApply", "RenderScene"};
volatile LONG g_count[kCounters];

void Count(Counter c) { InterlockedIncrement(&g_count[c]); }

DWORD WINAPI SummaryThread(void*) {
    const DWORD kPeriodMs = 10000;
    for (;;) {
        Sleep(kPeriodMs);
        char line[512];
        int len = 0;
        for (int i = 0; i < kCounters; ++i)
            len += snprintf(line + len, sizeof(line) - len, " %s=%ld", kCounterNames[i],
                            InterlockedExchange(&g_count[i], 0));
        Log("10s:%s", line);
    }
}

// ---------------------------------------------------------------- camera (game.exe)
// Loga cada camera na primeira vez que aparece. A struct comeca pelo nome (char[128]).
void SeeCamera(const void* cam, const char* via, const void* caller) {
    static const void* seen[64];
    static LONG used = 0;
    LONG n = used;
    for (LONG i = 0; i < n; ++i)
        if (seen[i] == cam) return;
    if (n >= 64) return;
    seen[n] = cam;
    used = n + 1;
    char name[128] = "?";
    __try {
        memcpy(name, cam, sizeof(name) - 1);
        name[sizeof(name) - 1] = 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        strcpy_s(name, "<ilegivel>");
    }
    Log("camera nova: %p nome=\"%s\" via %s (chamador %p)", cam, name, via, caller);
}

// Ordem de pushad (do topo para a base): EDI ESI EBP ESP EBX EDX ECX EAX, EFLAGS, retorno.
struct Regs {
    DWORD edi, esi, ebp, esp, ebx, edx, ecx, eax, eflags, ret;
};

void __cdecl OnCamSet(const Regs* r) {
    Count(kCamSet);
    SeeCamera(reinterpret_cast<const void*>(r->eax), "CamSet", reinterpret_cast<const void*>(r->ret));
}
void __cdecl OnCamApply(const Regs* r) {
    Count(kCamApply);
    SeeCamera(reinterpret_cast<const void*>(r->eax), "CamApply", reinterpret_cast<const void*>(r->ret));
}
void __cdecl OnRenderScene(const Regs*) { Count(kRenderScene); }

// As funcoes do jogo usam convencao propria (this em EAX): o detour preserva todos os
// registradores e segue para o trampolim.
#define GAME_DETOUR(name, handler)             \
    void* name##Orig = nullptr;                \
    __declspec(naked) void name##Detour() {    \
        __asm { pushfd }                       \
        __asm { pushad }                       \
        __asm { mov eax, esp }                 \
        __asm { cld }                          \
        __asm { push eax }                     \
        __asm { call handler }                 \
        __asm { add esp, 4 }                   \
        __asm { popad }                        \
        __asm { popfd }                        \
        __asm { jmp dword ptr [name##Orig] }   \
    }

GAME_DETOUR(CamSet, OnCamSet)
GAME_DETOUR(CamApply, OnCamApply)
GAME_DETOUR(RenderScene, OnRenderScene)

struct GameHook {
    const char* name;
    DWORD address;
    BYTE prologue[16];
    void* detour;
    void** original;
};

const GameHook kGameHooks[] = {
    {"CamSet", 0x004F35B0,
     {0x83, 0xEC, 0x34, 0x53, 0x8B, 0xD8, 0xD9, 0x83, 0x24, 0x02, 0x00, 0x00, 0x55, 0xD8, 0x1D, 0x08},
     CamSetDetour, &CamSetOrig},
    {"CamApply", 0x004F4DE0,
     {0x51, 0x8D, 0x90, 0x8C, 0x00, 0x00, 0x00, 0xE8, 0xC4, 0xE7, 0xFF, 0xFF, 0x8B, 0x15, 0x98, 0xA2},
     CamApplyDetour, &CamApplyOrig},
    {"RenderScene", 0x004AC3B0,
     {0x81, 0xEC, 0x94, 0x00, 0x00, 0x00, 0x53, 0x55, 0x56, 0x8B, 0xF0, 0x83, 0x7E, 0x0C, 0x00, 0x57},
     RenderSceneDetour, &RenderSceneOrig},
};

bool Hook(const char* name, void* target, void* detour, void** original) {
    MH_STATUS s = MH_CreateHook(target, detour, original);
    if (s == MH_OK) s = MH_EnableHook(target);
    Log("hook %s em %p: %s", name, target, MH_StatusToString(s));
    return s == MH_OK;
}

bool ExeMatches() {
    char path[MAX_PATH];
    if (!GetModuleFileNameA(nullptr, path, MAX_PATH)) return false;
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    HCRYPTPROV prov = 0;
    HCRYPTHASH hash = 0;
    char hex[41] = "";
    if (CryptAcquireContextA(&prov, nullptr, nullptr, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT) &&
        CryptCreateHash(prov, CALG_SHA1, 0, 0, &hash)) {
        static BYTE buf[1 << 16];
        DWORD got = 0;
        bool ok = true;
        while ((ok = ReadFile(f, buf, sizeof(buf), &got, nullptr) != 0) && got)
            ok = CryptHashData(hash, buf, got, 0) != 0;
        BYTE digest[20];
        DWORD size = sizeof(digest);
        if (ok && CryptGetHashParam(hash, HP_HASHVAL, digest, &size, 0))
            for (DWORD i = 0; i < size; ++i) sprintf_s(hex + 2 * i, 3, "%02x", digest[i]);
    }
    if (hash) CryptDestroyHash(hash);
    if (prov) CryptReleaseContext(prov, 0);
    CloseHandle(f);
    Log("exe %s SHA-1 %s", path, hex);
    return strcmp(hex, kExeSha1) == 0;
}

void HookGame() {
    if (!ExeMatches()) {
        Log("SHA-1 diferente do esperado: nenhum hook por endereco");
        return;
    }
    for (const GameHook& h : kGameHooks) {
        void* target = reinterpret_cast<void*>(h.address);
        if (memcmp(target, h.prologue, sizeof(h.prologue)) != 0) {
            Log("hook %s: prologo em %p nao confere, pulado", h.name, target);
            continue;
        }
        Hook(h.name, target, h.detour, h.original);
    }
}

// ---------------------------------------------------------------- Direct3D 9
using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND,
                                             const RGNDATA*);
using ChainPresentFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DSwapChain9*, const RECT*, const RECT*,
                                                  HWND, const RGNDATA*, DWORD);
using ResetFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using SetTransformFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DTRANSFORMSTATETYPE,
                                                  const D3DMATRIX*);
using SetVsConstFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, UINT, const float*, UINT);
using CreateDeviceFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD,
                                                  D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
using CreateD3D9Fn = IDirect3D9*(WINAPI*)(UINT);

PresentFn oPresent;
ChainPresentFn oChainPresent;
ResetFn oReset;
SetTransformFn oSetTransform;
SetVsConstFn oSetVsConst;
CreateDeviceFn oCreateDevice;
CreateD3D9Fn oCreateD3D9;

void LogParams(const char* what, const D3DPRESENT_PARAMETERS& p) {
    Log("%s: %ux%u fmt=%d buffers=%u msaa=%d swap=%d janela=%p windowed=%d depth=%d/%d flags=0x%lx "
        "hz=%u interval=0x%x",
        what, p.BackBufferWidth, p.BackBufferHeight, p.BackBufferFormat, p.BackBufferCount,
        p.MultiSampleType, p.SwapEffect, p.hDeviceWindow, p.Windowed, p.EnableAutoDepthStencil,
        p.AutoDepthStencilFormat, p.Flags, p.FullScreen_RefreshRateInHz, p.PresentationInterval);
}

HRESULT STDMETHODCALLTYPE hkPresent(IDirect3DDevice9* d, const RECT* s, const RECT* dst, HWND w,
                                    const RGNDATA* r) {
    Count(kPresentDevice);
    return oPresent(d, s, dst, w, r);
}
HRESULT STDMETHODCALLTYPE hkChainPresent(IDirect3DSwapChain9* c, const RECT* s, const RECT* dst,
                                         HWND w, const RGNDATA* r, DWORD f) {
    Count(kPresentChain);
    return oChainPresent(c, s, dst, w, r, f);
}
HRESULT STDMETHODCALLTYPE hkReset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* p) {
    Count(kReset);
    if (p) LogParams("Reset", *p);
    HRESULT hr = oReset(d, p);
    Log("Reset -> 0x%08lx", hr);
    return hr;
}
HRESULT STDMETHODCALLTYPE hkSetTransform(IDirect3DDevice9* d, D3DTRANSFORMSTATETYPE t,
                                         const D3DMATRIX* m) {
    if (t == D3DTS_VIEW) Count(kSetView);
    else if (t == D3DTS_PROJECTION) Count(kSetProj);
    else if (t == D3DTS_WORLD) Count(kSetWorld);
    return oSetTransform(d, t, m);
}
HRESULT STDMETHODCALLTYPE hkSetVsConst(IDirect3DDevice9* d, UINT reg, const float* v, UINT n) {
    Count(kSetVsConst);
    return oSetVsConst(d, reg, v, n);
}

void* Slot(void* com, int index) { return (*static_cast<void***>(com))[index]; }

void HookDevice(IDirect3DDevice9* dev) {
    static bool done = false;
    if (done) return;
    done = true;
    Hook("Device::Reset", Slot(dev, 16), hkReset, reinterpret_cast<void**>(&oReset));
    Hook("Device::Present", Slot(dev, 17), hkPresent, reinterpret_cast<void**>(&oPresent));
    Hook("Device::SetTransform", Slot(dev, 44), hkSetTransform,
         reinterpret_cast<void**>(&oSetTransform));
    Hook("Device::SetVertexShaderConstantF", Slot(dev, 94), hkSetVsConst,
         reinterpret_cast<void**>(&oSetVsConst));
    IDirect3DSwapChain9* chain = nullptr;
    if (SUCCEEDED(dev->GetSwapChain(0, &chain)) && chain) {
        Hook("SwapChain::Present", Slot(chain, 3), hkChainPresent,
             reinterpret_cast<void**>(&oChainPresent));
        chain->Release();
    }
}

HRESULT STDMETHODCALLTYPE hkCreateDevice(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND focus,
                                         DWORD behavior, D3DPRESENT_PARAMETERS* p,
                                         IDirect3DDevice9** out) {
    Log("CreateDevice: adapter=%u tipo=%d foco=%p behavior=0x%lx", adapter, type, focus, behavior);
    if (p) LogParams("CreateDevice", *p);
    HRESULT hr = oCreateDevice(d3d, adapter, type, focus, behavior, p, out);
    Log("CreateDevice -> 0x%08lx device=%p", hr, out ? *out : nullptr);
    if (SUCCEEDED(hr) && out && *out) HookDevice(*out);
    return hr;
}

IDirect3D9* WINAPI hkCreateD3D9(UINT sdk) {
    IDirect3D9* d3d = oCreateD3D9(sdk);
    Log("Direct3DCreate9(%u) -> %p (chamador %p)", sdk, d3d, _ReturnAddress());
    static bool done = false;
    if (d3d && !done) {
        done = true;
        Hook("IDirect3D9::CreateDevice", Slot(d3d, 16), hkCreateDevice,
             reinterpret_cast<void**>(&oCreateDevice));
    }
    return d3d;
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(self);
    InitializeCriticalSection(&g_logLock);
    OpenLog(self);
    Log("shvr: plugin so de log carregado");
    MH_STATUS s = MH_Initialize();
    if (s != MH_OK) {
        Log("MH_Initialize: %s", MH_StatusToString(s));
        return TRUE;
    }
    HookGame();
    // A referencia a Direct3DCreate9 torna a d3d9.dll import estatico deste .asi, ja carregada
    // aqui. O endereco vem do GetProcAddress: &Direct3DCreate9 e o stub de import deste modulo.
    static void* volatile forceImport = reinterpret_cast<void*>(&Direct3DCreate9);
    (void)forceImport;
    if (void* create = reinterpret_cast<void*>(
            GetProcAddress(GetModuleHandleA("d3d9.dll"), "Direct3DCreate9")))
        Hook("Direct3DCreate9", create, hkCreateD3D9, reinterpret_cast<void**>(&oCreateD3D9));
    else
        Log("Direct3DCreate9 nao encontrado");
    HANDLE t = CreateThread(nullptr, 0, SummaryThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
    return TRUE;
}
