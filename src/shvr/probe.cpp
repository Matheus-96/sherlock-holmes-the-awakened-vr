// Sonda do caminho de render (#38). Duas saidas no shvr.log:
//  - "tr:" depois do F11: a ordem de 2 quadros (funcoes do jogo, alvos, clears, desenhos, constantes);
//  - "tipo:" sempre: quando muda o que o quadro contem (serve para detectar telas 2D).
#include "probe.h"
#include "log.h"

#include <atomic>
#include <cstdio>
#include <cstring>

namespace probe {
namespace {

const DWORD kPerFrameCamSet = 0x004F3A1F;  // retorno do CamSet do update por quadro
const int kTraceFrames = 2, kMaxBlocksPerPhase = 16, kMaxKindLinesPerSecond = 10;

std::atomic<bool> g_request{false};
int g_frames = 0;  // quadros que faltam tracar
long g_draws = 0, g_prims = 0, g_views = 0, g_projs = 0;  // desde a ultima linha do traco
int g_blocks = 0;  // blocos de constantes ja escritos na fase atual (desde a ultima funcao do jogo)
float g_lastBlock[16];
UINT g_lastReg = ~0u;
const BYTE* g_cam = nullptr;

// o que o quadro atual contem
struct Kind {
    long cam, frame, world, scene, draws;
} g_now;

bool Tracing() { return g_frames > 0; }

void FlushDraws() {
    if (g_draws || g_views || g_projs)
        Log("tr:   desenhos=%ld prims=%ld SetView=%ld SetProj=%ld", g_draws, g_prims, g_views, g_projs);
    g_draws = g_prims = g_views = g_projs = 0;
}

void LogFloats(const char* what, const float* m, int n) {
    char line[400];
    int len = 0;
    line[0] = 0;
    for (int i = 0; i < n && len < static_cast<int>(sizeof(line)) - 16; ++i)
        len += snprintf(line + len, sizeof(line) - len, " %.6g", m[i]);
    Log("tr:   %s%s", what, line);
}

void LogCamera() {
    if (!g_cam) return;
    __try {
        const float* xf = reinterpret_cast<const float*>(g_cam + 0xEC);
        const float* view = reinterpret_cast<const float*>(g_cam + 0x15C);
        const float* proj = reinterpret_cast<const float*>(g_cam + 0x19C);
        Log("tr:   camera %p tipo21c=%d", g_cam, *reinterpret_cast<const int*>(g_cam + 0x21C));
        LogFloats("cam.ec", xf, 12);
        LogFloats("cam.15c", view, 16);
        LogFloats("cam.19c", proj, 16);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void LogSurface(const char* what, DWORD index, IDirect3DSurface9* s) {
    D3DSURFACE_DESC d{};
    if (s) s->GetDesc(&d);
    Log("tr: %s %lu %p %ux%u fmt=%d", what, index, s, d.Width, d.Height, d.Format);
}

// ---------------------------------------------------------------- hooks D3D9
using Dev = IDirect3DDevice9*;
HRESULT(STDMETHODCALLTYPE* oStretch)(Dev, IDirect3DSurface9*, const RECT*, IDirect3DSurface9*,
                                     const RECT*, D3DTEXTUREFILTERTYPE);
HRESULT(STDMETHODCALLTYPE* oSetRt)(Dev, DWORD, IDirect3DSurface9*);
HRESULT(STDMETHODCALLTYPE* oSetDs)(Dev, IDirect3DSurface9*);
HRESULT(STDMETHODCALLTYPE* oBegin)(Dev);
HRESULT(STDMETHODCALLTYPE* oEnd)(Dev);
HRESULT(STDMETHODCALLTYPE* oClear)(Dev, DWORD, const D3DRECT*, DWORD, D3DCOLOR, float, DWORD);
HRESULT(STDMETHODCALLTYPE* oViewport)(Dev, const D3DVIEWPORT9*);
HRESULT(STDMETHODCALLTYPE* oDraw)(Dev, D3DPRIMITIVETYPE, UINT, UINT);
HRESULT(STDMETHODCALLTYPE* oDrawIndexed)(Dev, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
HRESULT(STDMETHODCALLTYPE* oDrawUp)(Dev, D3DPRIMITIVETYPE, UINT, const void*, UINT);
HRESULT(STDMETHODCALLTYPE* oDrawIndexedUp)(Dev, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*,
                                           D3DFORMAT, const void*, UINT);

void CountDraw(UINT prims) {
    ++g_now.draws;
    if (!Tracing()) return;
    ++g_draws;
    g_prims += prims;
}

HRESULT STDMETHODCALLTYPE hkStretch(Dev d, IDirect3DSurface9* src, const RECT* sr, IDirect3DSurface9* dst,
                                    const RECT* dr, D3DTEXTUREFILTERTYPE f) {
    if (Tracing()) {
        FlushDraws();
        LogSurface("StretchRect de", 0, src);
        LogSurface("StretchRect para", 0, dst);
    }
    return oStretch(d, src, sr, dst, dr, f);
}
HRESULT STDMETHODCALLTYPE hkSetRt(Dev d, DWORD i, IDirect3DSurface9* s) {
    if (Tracing()) {
        FlushDraws();
        LogSurface("SetRenderTarget", i, s);
    }
    return oSetRt(d, i, s);
}
HRESULT STDMETHODCALLTYPE hkSetDs(Dev d, IDirect3DSurface9* s) {
    if (Tracing()) {
        FlushDraws();
        LogSurface("SetDepthStencil", 0, s);
    }
    return oSetDs(d, s);
}
HRESULT STDMETHODCALLTYPE hkBegin(Dev d) {
    if (Tracing()) {
        FlushDraws();
        Log("tr: BeginScene");
    }
    return oBegin(d);
}
HRESULT STDMETHODCALLTYPE hkEnd(Dev d) {
    if (Tracing()) {
        FlushDraws();
        Log("tr: EndScene");
    }
    return oEnd(d);
}
HRESULT STDMETHODCALLTYPE hkClear(Dev d, DWORD n, const D3DRECT* r, DWORD flags, D3DCOLOR c, float z,
                                  DWORD st) {
    if (Tracing()) {
        FlushDraws();
        Log("tr: Clear flags=0x%lx cor=0x%08lx z=%.2f", flags, c, z);
    }
    return oClear(d, n, r, flags, c, z, st);
}
HRESULT STDMETHODCALLTYPE hkViewport(Dev d, const D3DVIEWPORT9* v) {
    if (Tracing() && v) {
        FlushDraws();
        Log("tr: SetViewport %lu,%lu %lux%lu", v->X, v->Y, v->Width, v->Height);
    }
    return oViewport(d, v);
}
HRESULT STDMETHODCALLTYPE hkDraw(Dev d, D3DPRIMITIVETYPE t, UINT start, UINT prims) {
    CountDraw(prims);
    return oDraw(d, t, start, prims);
}
HRESULT STDMETHODCALLTYPE hkDrawIndexed(Dev d, D3DPRIMITIVETYPE t, INT base, UINT minIndex, UINT verts,
                                        UINT start, UINT prims) {
    CountDraw(prims);
    return oDrawIndexed(d, t, base, minIndex, verts, start, prims);
}
HRESULT STDMETHODCALLTYPE hkDrawUp(Dev d, D3DPRIMITIVETYPE t, UINT prims, const void* v, UINT stride) {
    CountDraw(prims);
    return oDrawUp(d, t, prims, v, stride);
}
HRESULT STDMETHODCALLTYPE hkDrawIndexedUp(Dev d, D3DPRIMITIVETYPE t, UINT minIndex, UINT verts, UINT prims,
                                          const void* idx, D3DFORMAT fmt, const void* v, UINT stride) {
    CountDraw(prims);
    return oDrawIndexedUp(d, t, minIndex, verts, prims, idx, fmt, v, stride);
}

template <typename T>
void HookSlot(IDirect3DDevice9* dev, int slot, const char* name, void* detour, T* original) {
    Hook(name, (*reinterpret_cast<void***>(dev))[slot], detour, reinterpret_cast<void**>(original));
}

// Linha "tipo:" quando muda o que o quadro contem, com quantos quadros durou o tipo anterior.
void WatchKind() {
    static Kind last{};
    static int lastMode = -1;
    static DWORD lastBlend = 0;
    static long run = 0;
    static ULONGLONG since = 0, window = 0;
    static int lines = 0;
    static long suppressed = 0;
    int mode = -1;
    DWORD flags = 0;
    __try {
        mode = *reinterpret_cast<const int*>(0x007DA1B8);
        flags = *reinterpret_cast<const DWORD*>(0x007DA1AC);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    const ULONGLONG now = GetTickCount64();
    const bool changed = !g_now.cam != !last.cam || !g_now.frame != !last.frame ||
                         !g_now.world != !last.world || mode != lastMode || (flags & 0x10) != lastBlend;
    // o reflexo fica fora da condicao (pode alternar a cada quadro); o limite e por segundo
    if (now - window >= 1000) {
        if (suppressed) Log("tipo: %ld trocas suprimidas", suppressed);
        window = now;
        lines = 0;
        suppressed = 0;
    }
    if (changed && lines >= kMaxKindLinesPerSecond) ++suppressed;
    if (changed && lines < kMaxKindLinesPerSecond) {
        ++lines;
        Log("tipo: cam=%ld render=%ld mundo=%ld reflexo=%ld desenhos=%ld modo=%d blender=%d "
            "(anterior: %ld quadros, %llu ms)",
            g_now.cam, g_now.frame, g_now.world, g_now.scene, g_now.draws, mode, (flags & 0x10) != 0, run,
            since ? now - since : 0);
        run = 0;
        since = now;
    }
    ++run;
    last = g_now;
    lastMode = mode;
    lastBlend = flags & 0x10;
    g_now = Kind{};
}

}  // namespace

void Request() { g_request = true; }

// ---------------------------------------------------------------- watchpoint de escrita (#39)
// Registradores de debug da thread do jogo apontam para cena+0x39c (DR0) e cena+0x3a0 (DR1).
// O handler vetorizado registra o EIP de quem escreve (so o primeiro de cada EIP, mais contagem).
struct WriteHit { DWORD eip; DWORD field; volatile LONG n; DWORD lastVal; };
WriteHit g_hits[48];
volatile LONG g_hitCount = 0;
DWORD g_watchBase = 0;

LONG CALLBACK WatchVeh(PEXCEPTION_POINTERS ep) {
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT* c = ep->ContextRecord;
    if (!(c->Dr6 & 0xF)) return EXCEPTION_CONTINUE_SEARCH;
    DWORD field = (c->Dr6 & 1) ? 0x39C : (c->Dr6 & 2) ? 0x3A0 : 0;
    DWORD val = 0;
    if (g_watchBase && field) val = *reinterpret_cast<const DWORD*>(g_watchBase + field);
    LONG cnt = g_hitCount;
    WriteHit* h = nullptr;
    for (LONG i = 0; i < cnt; ++i)
        if (g_hits[i].eip == c->Eip && g_hits[i].field == field) { h = &g_hits[i]; break; }
    if (!h && cnt < 48) {
        h = &g_hits[cnt];
        h->eip = c->Eip;
        h->field = field;
        h->n = 0;
        g_hitCount = cnt + 1;
    }
    if (h) {
        ++h->n;
        h->lastVal = val;
    }
    c->Dr6 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}

void ArmWatch(DWORD scene) {
    static bool veh = false;
    if (!veh) {
        veh = true;
        AddVectoredExceptionHandler(1, WatchVeh);
    }
    CONTEXT c{};
    c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    HANDLE th = GetCurrentThread();
    if (!GetThreadContext(th, &c)) {
        Log("watch: GetThreadContext falhou (%lu)", GetLastError());
        return;
    }
    g_watchBase = scene;
    c.Dr0 = scene + 0x39C;
    c.Dr1 = scene + 0x3A0;
    c.Dr6 = 0;
    c.Dr7 = 0x00DD0005;  // L0 L1, escrita, 4 bytes
    BOOL ok = SetThreadContext(th, &c);
    Log("watch: armado cena=%08lX dr0=%08lX dr1=%08lX ok=%d", scene, c.Dr0, c.Dr1, ok);
}

void LogWatch() {
    LONG cnt = g_hitCount;
    for (LONG i = 0; i < cnt; ++i) {
        LONG n = InterlockedExchange(&g_hits[i].n, 0);
        if (n) Log("escrita: eip=%08lX campo=+%03lX n=%ld valor=%08lX", g_hits[i].eip, g_hits[i].field, n, g_hits[i].lastVal);
    }
}

// ---------------------------------------------------------------- raycast do picking (#39)
// 0x623800 e chamada por 0x4F4440 como (origem*, direcao*, comprimento(float), 0x99). Detour naked:
// copia os argumentos para g_ray quando o chamador esta dentro de 0x4F4440..0x4F464E e salta ao original.
struct RayArgs { DWORD ret; float o[3]; float d[3]; float len; DWORD flags; volatile LONG n; };
RayArgs g_ray;
void* g_rayOrig = nullptr;
__declspec(naked) void rayDetour() {
    __asm {
        push eax
        push ecx
        mov eax, [esp + 8]             // retorno
        cmp eax, 0x004F4440
        jb done
        cmp eax, 0x004F464E
        ja done
        mov dword ptr [g_ray], eax
        mov eax, [esp + 12]            // origem*
        mov ecx, [eax]
        mov dword ptr [g_ray + 4], ecx
        mov ecx, [eax + 4]
        mov dword ptr [g_ray + 8], ecx
        mov ecx, [eax + 8]
        mov dword ptr [g_ray + 12], ecx
        mov eax, [esp + 16]            // direcao*
        mov ecx, [eax]
        mov dword ptr [g_ray + 16], ecx
        mov ecx, [eax + 4]
        mov dword ptr [g_ray + 20], ecx
        mov ecx, [eax + 8]
        mov dword ptr [g_ray + 24], ecx
        mov eax, [esp + 20]
        mov dword ptr [g_ray + 28], eax  // comprimento (float)
        mov eax, [esp + 24]
        mov dword ptr [g_ray + 32], eax  // flags
        lock inc dword ptr [g_ray + 36]
    done:
        pop ecx
        pop eax
        jmp dword ptr [g_rayOrig]
    }
}
void InstallRayHook() { Hook("raycast 623800", reinterpret_cast<void*>(0x00623800), reinterpret_cast<void*>(rayDetour), &g_rayOrig); }
void LogRay() {
    LONG n = InterlockedExchange(&g_ray.n, 0);
    if (n) Log("raio: n=%ld ret=%08lX origem=(%.3f %.3f %.3f) dir=(%.3f %.3f %.3f) comp=%.3f flags=0x%lX", n, g_ray.ret,
               g_ray.o[0], g_ray.o[1], g_ray.o[2], g_ray.d[0], g_ray.d[1], g_ray.d[2], g_ray.len, g_ray.flags);
}

void InstallCallCounters();
void LogCallCounters();

void HookDevice(IDirect3DDevice9* dev) {
    static bool countersDone = false;
    if (!countersDone) {
        countersDone = true;
        InstallCallCounters();
        InstallRayHook();
    }
    HookSlot(dev, 34, "Device::StretchRect", hkStretch, &oStretch);
    HookSlot(dev, 37, "Device::SetRenderTarget", hkSetRt, &oSetRt);
    HookSlot(dev, 39, "Device::SetDepthStencilSurface", hkSetDs, &oSetDs);
    HookSlot(dev, 41, "Device::BeginScene", hkBegin, &oBegin);
    HookSlot(dev, 42, "Device::EndScene", hkEnd, &oEnd);
    HookSlot(dev, 43, "Device::Clear", hkClear, &oClear);
    HookSlot(dev, 47, "Device::SetViewport", hkViewport, &oViewport);
    HookSlot(dev, 81, "Device::DrawPrimitive", hkDraw, &oDraw);
    HookSlot(dev, 82, "Device::DrawIndexedPrimitive", hkDrawIndexed, &oDrawIndexed);
    HookSlot(dev, 83, "Device::DrawPrimitiveUP", hkDrawUp, &oDrawUp);
    HookSlot(dev, 84, "Device::DrawIndexedPrimitiveUP", hkDrawIndexedUp, &oDrawIndexedUp);
}

void Event(const char* name, DWORD eax, DWORD ret) {
    if (!strcmp(name, "RenderFrame")) ++g_now.frame;
    if (!strcmp(name, "RenderWorld")) ++g_now.world;
    if (!strcmp(name, "RenderScene")) ++g_now.scene;
    if (!Tracing()) return;
    FlushDraws();
    Log("tr: %s eax=%08lx ret=%08lx", name, eax, ret);
    g_blocks = 0;
    g_lastReg = ~0u;
    // aqui o CamSet deste quadro ja rodou e o reflexo ja restaurou a camera
    if (!strcmp(name, "RenderWorld")) LogCamera();
}

void CamSet(const BYTE* cam, DWORD ret) {
    if (ret == kPerFrameCamSet) {
        g_cam = cam;
        ++g_now.cam;
    }
    if (!Tracing()) return;
    FlushDraws();
    Log("tr: CamSet cam=%p ret=%08lx", cam, ret);
}

void VsConstants(UINT reg, const float* v, UINT count) {
    if (!Tracing() || !v || count < 3 || g_blocks >= kMaxBlocksPerPhase) return;
    const size_t bytes = (count < 4 ? count * 4 : 16) * sizeof(float);
    if (reg == g_lastReg && !memcmp(v, g_lastBlock, bytes)) return;
    g_lastReg = reg;
    memcpy(g_lastBlock, v, bytes);
    ++g_blocks;
    FlushDraws();
    char what[32];
    snprintf(what, sizeof(what), "vsc c%u n=%u", reg, count);
    LogFloats(what, v, count < 4 ? count * 4 : 16);
}

void Transform(D3DTRANSFORMSTATETYPE t) {
    if (!Tracing()) return;
    if (t == D3DTS_VIEW) ++g_views;
    if (t == D3DTS_PROJECTION) ++g_projs;
}


// ---------------------------------------------------------------- picking (#39)
// Replica de leitura do handler 0x5d1480 (getActionModel): global 0x7da260 -> cena corrente
// -> campo +0x3a0. So le. Roda na thread do jogo, no Present, uma vez por 100 ms.
// A resolucao do handle usa a propria funcao do jogo (0x43c970, ponteiro em EAX, resultado em EAX).
DWORD ResolveHandle(DWORD slot) {
    DWORD r = 0;
    const DWORD fn = 0x0043C970;
    __asm {
        push esi
        mov eax, slot
        call fn
        mov r, eax
        xor ecx, ecx
        xor edx, edx
        pop esi
    }
    return r;
}

bool Readable(DWORD p, DWORD n) { return p > 0x10000 && !IsBadReadPtr(reinterpret_cast<void*>(p), n); }
DWORD Rd(DWORD p) { return *reinterpret_cast<const DWORD*>(p); }

void PickSample() {
    static DWORD lastTick = 0;
    static DWORD lastScene = ~0u, lastA = ~0u, lastB = ~0u;
    DWORD now = GetTickCount();
    if (now - lastTick < 100) return;
    lastTick = now;
    DWORD g = 0, scene = 0, a = 0, b = 0, state = 0;
    __try {
        g = Rd(0x7DA260);
        if (Readable(g, 0x150) && *reinterpret_cast<const BYTE*>(g + 0x140) == 0) {
            int idx = static_cast<int>(Rd(g + 0x1C)), cnt = static_cast<int>(Rd(g + 0x18));
            DWORD arr = Rd(g + 0x10);
            if (idx >= 0 && idx <= cnt - 1 && Readable(arr, (idx + 1) * 4) && Rd(arr + idx * 4) != 0) {
                DWORD p = ResolveHandle(arr + idx * 4);
                if (Readable(p, 4) && Rd(p) != 0) {
                    DWORD obj = Rd(p);
                    if (Readable(obj, 0x3C0)) {
                        int si = static_cast<int>(Rd(obj + 0x3B0));
                        DWORD tbl = Rd(obj + 0x3B8);
                        if (si >= 0 && Readable(tbl, (si + 1) * 4)) {
                            scene = Rd(tbl + si * 4);
                            if (Readable(scene, 0x3B0)) {
                                a = Rd(scene + 0x39C);
                                b = Rd(scene + 0x3A0);
                                state = 1;
                            }
                        }
                    }
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        state = 2;
    }
    static DWORD armed = 0;
    if (state == 1 && scene && scene != armed) {
        armed = scene;
        ArmWatch(scene);
    }
    if (scene == lastScene && a == lastA && b == lastB) return;
    lastScene = scene;
    lastA = a;
    lastB = b;
    char name[40] = "";
    __try {
        if (state == 1 && Readable(b, 8)) {
            int n = 0;
            for (; n < 39; ++n) {
                char c = *reinterpret_cast<const char*>(b + n);
                if (c < 32 || c > 126) break;
                name[n] = c;
            }
            name[n] = 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        name[0] = 0;
    }
    Log("pick: estado=%lu g=%08lX cena=%08lX +39c=%08lX +3a0=%08lX texto=\"%s\"", state, g, scene, a, b, name);
}

// ---------------------------------------------------------------- contadores de chamada (#39)
// Detour "naked": soma 1 num contador e salta para o original, sem tocar em registradores nem na pilha.
// Serve para descobrir qual rotina que escreve o campo de picking roda por quadro.
struct CallCounter { DWORD addr; const char* name; volatile LONG n; void* orig; DWORD firstRet; };
CallCounter g_cc[] = {
    {0x0048F340, "48F340", 0, nullptr, 0}, {0x0048F3E0, "48F3E0", 0, nullptr, 0},
    {0x004ECD10, "4ECD10", 0, nullptr, 0}, {0x004ECEB0, "4ECEB0", 0, nullptr, 0},
    {0x004F31A0, "4F31A0", 0, nullptr, 0}, {0x004F3780, "4F3780", 0, nullptr, 0},
    {0x004F3FC0, "4F3FC0", 0, nullptr, 0}, {0x005D1480, "5D1480", 0, nullptr, 0},
};
#define CC_DETOUR(I) \
    __declspec(naked) void ccDetour##I() { \
        __asm { lock inc dword ptr [g_cc + (I) * 20 + 8] } \
        __asm { cmp dword ptr [g_cc + (I) * 20 + 16], 0 } \
        __asm { jne skip } \
        __asm { push eax } \
        __asm { mov eax, [esp + 4] } \
        __asm { mov dword ptr [g_cc + (I) * 20 + 16], eax } \
        __asm { pop eax } \
        __asm { skip: } \
        __asm { jmp dword ptr [g_cc + (I) * 20 + 12] } \
    }
CC_DETOUR(0) CC_DETOUR(1) CC_DETOUR(2) CC_DETOUR(3) CC_DETOUR(4) CC_DETOUR(5) CC_DETOUR(6) CC_DETOUR(7)
void (*const g_ccDetours[])() = {ccDetour0, ccDetour1, ccDetour2, ccDetour3, ccDetour4, ccDetour5, ccDetour6, ccDetour7};

void InstallCallCounters() {
    static_assert(sizeof(CallCounter) == 20, "CC_DETOUR assume 20 bytes");
    for (int i = 0; i < 8; ++i) {
        char nm[32];
        snprintf(nm, sizeof(nm), "conta %s", g_cc[i].name);
        Hook(nm, reinterpret_cast<void*>(g_cc[i].addr), reinterpret_cast<void*>(g_ccDetours[i]), &g_cc[i].orig);
    }
}

void LogCallCounters() {
    char line[300];
    int len = 0;
    for (int i = 0; i < 8; ++i) {
        LONG n = InterlockedExchange(&g_cc[i].n, 0);
        if (n) len += snprintf(line + len, sizeof(line) - len, " %s=%ld(ret %08lX)", g_cc[i].name, n, g_cc[i].firstRet);
    }
    if (len) Log("conta:%s", line);
}

void OnPresent() {
    PickSample();
    static DWORD lastCc = 0;
    if (GetTickCount() - lastCc >= 1000) {
        lastCc = GetTickCount();
        LogCallCounters();
        LogWatch();
        LogRay();
    }
    if (Tracing()) {
        FlushDraws();
        Log("tr: Present");
        if (--g_frames == 0) Log("tr: fim");
    } else if (g_request.exchange(false)) {
        g_frames = kTraceFrames;
        g_blocks = 0;
        g_draws = g_prims = g_views = g_projs = 0;
        Log("tr: inicio (%d quadros)", kTraceFrames);
    }
    WatchKind();
}

}  // namespace probe
