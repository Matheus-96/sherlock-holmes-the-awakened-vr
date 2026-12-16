// Entrada (#39): sonda (log) e ponto de injecao dos controles Touch (controls::Inject no
// GetDeviceData do teclado e do mouse).
//
// DirectInput: patch de vtable (nao inline) no IDirectInput8 e em cada classe de device, com o
// original guardado por vtable. Win32: MinHook nas APIs de teclado, cursor e fila de mensagens.
// Saida no shvr.log:
//  - "in-di:" na criacao e configuracao dos devices;
//  - "in-chamador:" na primeira vez que cada chamador (game.exe+RVA) usa cada API;
//  - "in:" uma vez por segundo, so quando ha atividade. Casar com as linhas "tipo:" e "MARK n".
#include "inputprobe.h"
#include "controls.h"
#include "log.h"

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <intrin.h>
#include <MinHook.h>

bool Hook(const char* name, void* target, void* detour, void** original);

namespace inputprobe {
namespace {

HMODULE g_self = nullptr;

// ---------------------------------------------------------------- contadores
enum C {
    kKbState, kKbData, kMouseState, kMouseData, kOtherState, kOtherData, kAcquire, kPoll,
    kGetKeyboardState, kGetAsyncKeyState, kGetKeyState, kGetCursorPos, kSetCursorPos, kClipCursor,
    kShowCursor, kSetCursor,
    kMsgMouseMove, kMsgMouseBtn, kMsgWheel, kMsgKey, kMsgChar, kMsgOther,
    kCount
};
const char* const kNames[kCount] = {
    "kbEstado", "kbDados", "mouseEstado", "mouseDados", "outroEstado", "outroDados", "Acquire", "Poll",
    "GetKeyboardState", "GetAsyncKeyState", "GetKeyState", "GetCursorPos", "SetCursorPos", "ClipCursor",
    "ShowCursor", "SetCursor",
    "WM_MOUSEMOVE", "WM_xBUTTON", "WM_WHEEL", "WM_KEY", "WM_CHAR", "WM_outra"};
volatile LONG g_n[kCount];

// acumuladores do mouse e das teclas (escritos pela thread do jogo, lidos e zerados por LogSecond)
volatile LONG g_mdx, g_mdy, g_mdz, g_mbtn;
BYTE g_kbSeen[256];     // scancodes vistos pressionados neste segundo
BYTE g_kbEver[256];     // ja logados como "tecla nova"
BYTE g_dataOfsSeen[32]; // deslocamentos de GetDeviceData do mouse (0=X,4=Y,8=Z,12+=botoes)

void Bump(C c) { InterlockedIncrement(&g_n[c]); }

// ---------------------------------------------------------------- chamadores
struct Seen { const char* api; void* ret; };
Seen g_seen[160];
LONG g_seenN = 0;

void Caller(const char* api, void* ret) {
    LONG n = g_seenN;
    for (LONG i = 0; i < n; ++i)
        if (g_seen[i].ret == ret && g_seen[i].api == api) return;
    if (n >= 160) return;
    g_seen[n] = {api, ret};
    g_seenN = n + 1;
    HMODULE m = nullptr;
    char name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCSTR>(ret), &m)) {
        char full[MAX_PATH];
        if (GetModuleFileNameA(m, full, MAX_PATH)) {
            const char* base = strrchr(full, '\\');
            strcpy_s(name, base ? base + 1 : full);
        }
    }
    Log("in-chamador: %s por %s+0x%lX (%p)", api, name,
        static_cast<unsigned long>(reinterpret_cast<BYTE*>(ret) - reinterpret_cast<BYTE*>(m)), ret);
}

bool Own(void* ret) {
    HMODULE m = nullptr;
    return GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              static_cast<LPCSTR>(ret), &m) && m == g_self;
}

// ---------------------------------------------------------------- DirectInput (vtable)
enum Kind { kKeyboard = 1, kMouse = 2, kOther = 3 };
struct Dev { void* self; int kind; };
Dev g_devs[16];
int g_devN = 0;

int KindOf(void* self) {
    for (int i = 0; i < g_devN; ++i)
        if (g_devs[i].self == self) return g_devs[i].kind;
    return kOther;
}

// original por vtable: a mesma funcao serve a todos os devices da classe
struct Orig { void** vtbl; void* fn[32]; };
Orig g_origs[8];
int g_origN = 0;

void* OrigOf(void* self, int slot) {
    void** vt = *reinterpret_cast<void***>(self);
    for (int i = 0; i < g_origN; ++i)
        if (g_origs[i].vtbl == vt) return g_origs[i].fn[slot];
    return nullptr;
}

bool Patch(void* obj, int slot, void* detour, const char* what) {
    void** vt = *reinterpret_cast<void***>(obj);
    Orig* o = nullptr;
    for (int i = 0; i < g_origN; ++i)
        if (g_origs[i].vtbl == vt) o = &g_origs[i];
    if (!o) {
        if (g_origN >= 8) return false;
        o = &g_origs[g_origN++];
        o->vtbl = vt;
    }
    if (o->fn[slot]) return true;  // ja feito
    DWORD old;
    if (!VirtualProtect(&vt[slot], sizeof(void*), PAGE_READWRITE, &old)) return false;
    o->fn[slot] = vt[slot];
    vt[slot] = detour;
    VirtualProtect(&vt[slot], sizeof(void*), old, &old);
    Log("in-di: vtable %p slot %d (%s) original %p", vt, slot, what, o->fn[slot]);
    return true;
}

struct Guid { DWORD d1; WORD d2, d3; BYTE d4[8]; };
struct DataFormat { DWORD size, objSize, flags, dataSize, numObjs; void* objs; };
struct ObjData { DWORD ofs, data, time, seq; ULONG_PTR app; };

HRESULT __stdcall dGetDeviceState(void* self, DWORD cb, void* data) {
    auto fn = reinterpret_cast<HRESULT(__stdcall*)(void*, DWORD, void*)>(OrigOf(self, 9));
    HRESULT hr = fn(self, cb, data);
    int kind = KindOf(self);
    if (SUCCEEDED(hr) && data) {
        if (kind == kKeyboard) {
            Bump(kKbState);
            const BYTE* k = static_cast<const BYTE*>(data);
            for (DWORD i = 0; i < cb && i < 256; ++i)
                if (k[i] & 0x80) g_kbSeen[i] = 1;
        } else if (kind == kMouse && cb >= 12) {
            Bump(kMouseState);
            const LONG* m = static_cast<const LONG*>(data);
            InterlockedExchangeAdd(&g_mdx, m[0]);
            InterlockedExchangeAdd(&g_mdy, m[1]);
            InterlockedExchangeAdd(&g_mdz, m[2]);
            const BYTE* b = static_cast<const BYTE*>(data) + 12;
            for (DWORD i = 0; i + 12 < cb && i < 8; ++i)
                if (b[i] & 0x80) InterlockedOr(&g_mbtn, 1L << i);
        } else {
            Bump(kOtherState);
        }
    }
    static bool first[4];
    if (!first[kind]) {
        first[kind] = true;
        Caller(kind == kKeyboard ? "DI kb GetDeviceState" : kind == kMouse ? "DI mouse GetDeviceState"
                                                                          : "DI outro GetDeviceState",
               _ReturnAddress());
        Log("in-di: primeiro GetDeviceState kind=%d cb=%lu hr=0x%08lX", kind, cb, hr);
    }
    return hr;
}

HRESULT __stdcall dGetDeviceData(void* self, DWORD cbData, void* rgdod, DWORD* inOut, DWORD flags) {
    DWORD asked = inOut ? *inOut : 0;
    auto fn = reinterpret_cast<HRESULT(__stdcall*)(void*, DWORD, void*, DWORD*, DWORD)>(OrigOf(self, 10));
    HRESULT hr = fn(self, cbData, rgdod, inOut, flags);
    int kind = KindOf(self);
    if ((kind == kKeyboard || kind == kMouse) && inOut && !(flags & 1)  /* DIGDD_PEEK */)
        controls::Inject(kind, rgdod, cbData, inOut, asked, &hr);
    if (SUCCEEDED(hr) && inOut && rgdod && cbData >= sizeof(DWORD) * 2) {
        DWORD got = *inOut;
        for (DWORD i = 0; i < got; ++i) {
            const ObjData* e = reinterpret_cast<const ObjData*>(static_cast<const BYTE*>(rgdod) + i * cbData);
            if (kind == kKeyboard) {
                if (e->data & 0x80 && e->ofs < 256) g_kbSeen[e->ofs] = 1;
            } else if (kind == kMouse) {
                if (e->ofs == 0) InterlockedExchangeAdd(&g_mdx, static_cast<LONG>(e->data));
                else if (e->ofs == 4) InterlockedExchangeAdd(&g_mdy, static_cast<LONG>(e->data));
                else if (e->ofs == 8) InterlockedExchangeAdd(&g_mdz, static_cast<LONG>(e->data));
                else if (e->ofs >= 12 && e->ofs < 20 && (e->data & 0x80)) InterlockedOr(&g_mbtn, 1L << (e->ofs - 12));
                if (e->ofs < 32) g_dataOfsSeen[e->ofs] = 1;
            }
        }
        Bump(kind == kKeyboard ? kKbData : kind == kMouse ? kMouseData : kOtherData);
    }
    static bool first[4];
    if (!first[kind]) {
        first[kind] = true;
        Caller(kind == kKeyboard ? "DI kb GetDeviceData" : kind == kMouse ? "DI mouse GetDeviceData"
                                                                         : "DI outro GetDeviceData",
               _ReturnAddress());
        Log("in-di: primeiro GetDeviceData kind=%d cbObj=%lu pedidos=%lu flags=0x%lX hr=0x%08lX", kind, cbData,
            asked, flags, hr);
    }
    return hr;
}

HRESULT __stdcall dAcquire(void* self) {
    auto fn = reinterpret_cast<HRESULT(__stdcall*)(void*)>(OrigOf(self, 7));
    HRESULT hr = fn(self);
    Bump(kAcquire);
    static int logged;
    if (logged++ < 12) Log("in-di: Acquire kind=%d hr=0x%08lX", KindOf(self), hr);
    return hr;
}

HRESULT __stdcall dPoll(void* self) {
    auto fn = reinterpret_cast<HRESULT(__stdcall*)(void*)>(OrigOf(self, 25));
    Bump(kPoll);
    return fn(self);
}

HRESULT __stdcall dSetDataFormat(void* self, const DataFormat* f) {
    auto fn = reinterpret_cast<HRESULT(__stdcall*)(void*, const DataFormat*)>(OrigOf(self, 11));
    if (f && !IsBadReadPtr(f, sizeof(*f)))
        Log("in-di: SetDataFormat kind=%d dataSize=%lu numObjs=%lu flags=0x%lX", KindOf(self), f->dataSize,
            f->numObjs, f->flags);
    return fn(self, f);
}

HRESULT __stdcall dSetCooperativeLevel(void* self, HWND wnd, DWORD flags) {
    auto fn = reinterpret_cast<HRESULT(__stdcall*)(void*, HWND, DWORD)>(OrigOf(self, 13));
    Log("in-di: SetCooperativeLevel kind=%d hwnd=%p flags=0x%lX (1=EXCLUSIVE 2=NONEXCLUSIVE 4=FOREGROUND 8=BACKGROUND)",
        KindOf(self), wnd, flags);
    return fn(self, wnd, flags);
}

HRESULT __stdcall dSetProperty(void* self, const void* prop, const DWORD* header) {
    auto fn = reinterpret_cast<HRESULT(__stdcall*)(void*, const void*, const DWORD*)>(OrigOf(self, 6));
    // DIPROPDWORD: {dwSize, dwHeaderSize, dwObj, dwHow, dwData}
    DWORD dw = (header && !IsBadReadPtr(header, 20)) ? header[4] : 0;
    Log("in-di: SetProperty kind=%d prop=%p (1=BUFFERSIZE 2=AXISMODE 3=GRANULARITY ...) dw=%lu", KindOf(self), prop, dw);
    return fn(self, prop, header);
}

void PatchDevice(void* dev) {
    Patch(dev, 9, reinterpret_cast<void*>(dGetDeviceState), "GetDeviceState");
    Patch(dev, 10, reinterpret_cast<void*>(dGetDeviceData), "GetDeviceData");
    Patch(dev, 7, reinterpret_cast<void*>(dAcquire), "Acquire");
    Patch(dev, 25, reinterpret_cast<void*>(dPoll), "Poll");
    Patch(dev, 11, reinterpret_cast<void*>(dSetDataFormat), "SetDataFormat");
    Patch(dev, 13, reinterpret_cast<void*>(dSetCooperativeLevel), "SetCooperativeLevel");
    Patch(dev, 6, reinterpret_cast<void*>(dSetProperty), "SetProperty");
}

HRESULT __stdcall dCreateDevice(void* self, const Guid* guid, void** out, void* outer) {
    auto fn = reinterpret_cast<HRESULT(__stdcall*)(void*, const Guid*, void**, void*)>(OrigOf(self, 3));
    HRESULT hr = fn(self, guid, out, outer);
    int kind = kOther;
    if (guid) kind = guid->d1 == 0x6F1D2B61 ? kKeyboard : guid->d1 == 0x6F1D2B60 ? kMouse : kOther;
    Log("in-di: CreateDevice guid=%08lX-%04X-%04X kind=%d (1=teclado 2=mouse 3=outro) -> hr=0x%08lX dev=%p",
        guid ? guid->d1 : 0, guid ? guid->d2 : 0, guid ? guid->d3 : 0, kind, hr, out ? *out : nullptr);
    if (SUCCEEDED(hr) && out && *out && g_devN < 16) {
        g_devs[g_devN++] = {*out, kind};
        PatchDevice(*out);
    }
    return hr;
}

HRESULT __stdcall dEnumDevices(void* self, DWORD type, void* cb, void* ref, DWORD flags) {
    auto fn = reinterpret_cast<HRESULT(__stdcall*)(void*, DWORD, void*, void*, DWORD)>(OrigOf(self, 4));
    Log("in-di: EnumDevices type=%lu flags=0x%lX (4=teclado 2=mouse 5=gamepad/joystick; flags 1=ALLDEVICES)", type, flags);
    return fn(self, type, cb, ref, flags);
}

using CreateFn = HRESULT(WINAPI*)(HINSTANCE, DWORD, const Guid*, void**, void*);
CreateFn oDirectInput8Create = nullptr;

HRESULT WINAPI hkDirectInput8Create(HINSTANCE inst, DWORD ver, const Guid* riid, void** out, void* outer) {
    HRESULT hr = oDirectInput8Create(inst, ver, riid, out, outer);
    Log("in-di: DirectInput8Create ver=0x%lX riid=%08lX hr=0x%08lX obj=%p (A=BF798030 W=BF798031)", ver,
        riid ? riid->d1 : 0, hr, out ? *out : nullptr);
    if (SUCCEEDED(hr) && out && *out) {
        Patch(*out, 3, reinterpret_cast<void*>(dCreateDevice), "IDirectInput8::CreateDevice");
        Patch(*out, 4, reinterpret_cast<void*>(dEnumDevices), "IDirectInput8::EnumDevices");
    }
    return hr;
}

// ---------------------------------------------------------------- Win32
BOOL(WINAPI* oGetKeyboardState)(PBYTE);
SHORT(WINAPI* oGetAsyncKeyState)(int);
SHORT(WINAPI* oGetKeyState)(int);
BOOL(WINAPI* oGetCursorPos)(LPPOINT);
BOOL(WINAPI* oSetCursorPos)(int, int);
BOOL(WINAPI* oClipCursor)(const RECT*);
int(WINAPI* oShowCursor)(BOOL);
HCURSOR(WINAPI* oSetCursor)(HCURSOR);
BOOL(WINAPI* oPeekA)(LPMSG, HWND, UINT, UINT, UINT);
BOOL(WINAPI* oPeekW)(LPMSG, HWND, UINT, UINT, UINT);
BOOL(WINAPI* oGetMsgA)(LPMSG, HWND, UINT, UINT);
BOOL(WINAPI* oGetMsgW)(LPMSG, HWND, UINT, UINT);

BOOL WINAPI hkGetKeyboardState(PBYTE k) {
    void* r = _ReturnAddress();
    if (!Own(r)) { Bump(kGetKeyboardState); Caller("GetKeyboardState", r); }
    return oGetKeyboardState(k);
}
SHORT WINAPI hkGetAsyncKeyState(int vk) {
    void* r = _ReturnAddress();
    if (!Own(r)) { Bump(kGetAsyncKeyState); Caller("GetAsyncKeyState", r); }
    return oGetAsyncKeyState(vk);
}
SHORT WINAPI hkGetKeyState(int vk) {
    void* r = _ReturnAddress();
    if (!Own(r)) { Bump(kGetKeyState); Caller("GetKeyState", r); }
    return oGetKeyState(vk);
}
BOOL WINAPI hkGetCursorPos(LPPOINT p) {
    void* r = _ReturnAddress();
    if (!Own(r)) { Bump(kGetCursorPos); Caller("GetCursorPos", r); }
    return oGetCursorPos(p);
}
BOOL WINAPI hkSetCursorPos(int x, int y) {
    void* r = _ReturnAddress();
    if (!Own(r)) {
        Bump(kSetCursorPos);
        Caller("SetCursorPos", r);
        static int n;
        if (n++ < 6) Log("in-win32: SetCursorPos(%d,%d)", x, y);
    }
    return oSetCursorPos(x, y);
}
BOOL WINAPI hkClipCursor(const RECT* rc) {
    void* r = _ReturnAddress();
    Bump(kClipCursor);
    Caller("ClipCursor", r);
    if (rc) Log("in-win32: ClipCursor(%ld,%ld,%ld,%ld)", rc->left, rc->top, rc->right, rc->bottom);
    else Log("in-win32: ClipCursor(NULL)");
    return oClipCursor(rc);
}
int WINAPI hkShowCursor(BOOL show) {
    void* r = _ReturnAddress();
    int res = oShowCursor(show);
    if (!Own(r)) {
        Bump(kShowCursor);
        Caller("ShowCursor", r);
        Log("in-win32: ShowCursor(%d) -> contador %d", show, res);
    }
    return res;
}
HCURSOR WINAPI hkSetCursor(HCURSOR c) {
    void* r = _ReturnAddress();
    if (!Own(r)) {
        Bump(kSetCursor);
        Caller("SetCursor", r);
    }
    return oSetCursor(c);
}

void Classify(const MSG* m) {
    switch (m->message) {
        case WM_MOUSEMOVE: Bump(kMsgMouseMove); break;
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_LBUTTONDBLCLK: case WM_XBUTTONDOWN:
        case WM_XBUTTONUP: Bump(kMsgMouseBtn); break;
        case WM_MOUSEWHEEL: Bump(kMsgWheel); break;
        case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP: Bump(kMsgKey); break;
        case WM_CHAR: Bump(kMsgChar); break;
        default: Bump(kMsgOther); break;
    }
}

void AfterMsg(BOOL got, const MSG* m, UINT remove, void* ret, const char* api) {
    if (!got || !m || Own(ret)) return;
    if ((remove & PM_REMOVE) == 0 && strcmp(api, "GetMessage") != 0) return;
    Classify(m);
    if (m->message == WM_KEYDOWN || m->message == WM_CHAR || m->message == WM_LBUTTONDOWN ||
        m->message == WM_MOUSEMOVE)
        Caller(api, ret);
}

BOOL WINAPI hkPeekA(LPMSG m, HWND h, UINT a, UINT b, UINT rm) {
    BOOL r = oPeekA(m, h, a, b, rm);
    AfterMsg(r, m, rm, _ReturnAddress(), "PeekMessageA");
    return r;
}
BOOL WINAPI hkPeekW(LPMSG m, HWND h, UINT a, UINT b, UINT rm) {
    BOOL r = oPeekW(m, h, a, b, rm);
    AfterMsg(r, m, rm, _ReturnAddress(), "PeekMessageW");
    return r;
}
BOOL WINAPI hkGetMsgA(LPMSG m, HWND h, UINT a, UINT b) {
    BOOL r = oGetMsgA(m, h, a, b);
    AfterMsg(r, m, PM_REMOVE, _ReturnAddress(), "GetMessage");
    return r;
}
BOOL WINAPI hkGetMsgW(LPMSG m, HWND h, UINT a, UINT b) {
    BOOL r = oGetMsgW(m, h, a, b);
    AfterMsg(r, m, PM_REMOVE, _ReturnAddress(), "GetMessage");
    return r;
}

template <typename T>
void HookApi(const char* mod, const char* name, void* detour, T* orig) {
    HMODULE m = GetModuleHandleA(mod);
    if (!m) m = LoadLibraryA(mod);
    void* p = m ? reinterpret_cast<void*>(GetProcAddress(m, name)) : nullptr;
    if (!p) {
        Log("in: %s!%s nao encontrado", mod, name);
        return;
    }
    Hook(name, p, detour, reinterpret_cast<void**>(orig));
}

}  // namespace

void Install(void* ownModule) {
    g_self = static_cast<HMODULE>(ownModule);
    HookApi("dinput8.dll", "DirectInput8Create", reinterpret_cast<void*>(hkDirectInput8Create), &oDirectInput8Create);
    HookApi("user32.dll", "GetKeyboardState", reinterpret_cast<void*>(hkGetKeyboardState), &oGetKeyboardState);
    HookApi("user32.dll", "GetAsyncKeyState", reinterpret_cast<void*>(hkGetAsyncKeyState), &oGetAsyncKeyState);
    HookApi("user32.dll", "GetKeyState", reinterpret_cast<void*>(hkGetKeyState), &oGetKeyState);
    HookApi("user32.dll", "GetCursorPos", reinterpret_cast<void*>(hkGetCursorPos), &oGetCursorPos);
    HookApi("user32.dll", "SetCursorPos", reinterpret_cast<void*>(hkSetCursorPos), &oSetCursorPos);
    HookApi("user32.dll", "ClipCursor", reinterpret_cast<void*>(hkClipCursor), &oClipCursor);
    HookApi("user32.dll", "ShowCursor", reinterpret_cast<void*>(hkShowCursor), &oShowCursor);
    HookApi("user32.dll", "SetCursor", reinterpret_cast<void*>(hkSetCursor), &oSetCursor);
    HookApi("user32.dll", "PeekMessageA", reinterpret_cast<void*>(hkPeekA), &oPeekA);
    HookApi("user32.dll", "PeekMessageW", reinterpret_cast<void*>(hkPeekW), &oPeekW);
    HookApi("user32.dll", "GetMessageA", reinterpret_cast<void*>(hkGetMsgA), &oGetMsgA);
    HookApi("user32.dll", "GetMessageW", reinterpret_cast<void*>(hkGetMsgW), &oGetMsgW);
}

void LogSecond() {
    LONG n[kCount];
    bool any = false;
    for (int i = 0; i < kCount; ++i) {
        n[i] = InterlockedExchange(&g_n[i], 0);
        if (n[i]) any = true;
    }
    if (!any) return;
    char line[700];
    int len = 0;
    for (int i = 0; i < kCount; ++i)
        if (n[i]) len += snprintf(line + len, sizeof(line) - len, " %s=%ld", kNames[i], n[i]);
    LONG dx = InterlockedExchange(&g_mdx, 0), dy = InterlockedExchange(&g_mdy, 0);
    LONG dz = InterlockedExchange(&g_mdz, 0), btn = InterlockedExchange(&g_mbtn, 0);
    if (dx || dy || dz || btn)
        len += snprintf(line + len, sizeof(line) - len, " | mouse dx=%ld dy=%ld dz=%ld botoes=0x%lX", dx, dy, dz, btn);
    int keys = 0;
    char klist[200];
    int kl = 0;
    for (int i = 0; i < 256; ++i)
        if (g_kbSeen[i]) {
            g_kbSeen[i] = 0;
            if (kl < static_cast<int>(sizeof(klist)) - 6) kl += snprintf(klist + kl, sizeof(klist) - kl, " %02X", i);
            ++keys;
        }
    if (keys) len += snprintf(line + len, sizeof(line) - len, " | DIK=%s", klist);
    CURSORINFO ci{sizeof(ci)};
    if (GetCursorInfo(&ci))
        len += snprintf(line + len, sizeof(line) - len, " | cursor %s", (ci.flags & CURSOR_SHOWING) ? "visivel" : "oculto");
    Log("in:%s", line);
}

}  // namespace inputprobe
