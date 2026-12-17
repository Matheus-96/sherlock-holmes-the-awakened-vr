// Sonda do caminho de render (#38). Duas saidas no shvr.log:
//  - "tr:" depois do F11: a ordem de 2 quadros (funcoes do jogo, alvos, clears, desenhos, constantes);
//  - "tipo:" sempre: quando muda o que o quadro contem (serve para detectar telas 2D).
//  - #40: dentro do RenderFlush, cada desenho em detalhe ("tr:   2d"): FVF, shader, textura, matrizes e
//    o primeiro vertice. Responde se a camada 2D usa vertices ja transformados (XYZRHW) ou a projecao.
#include "probe.h"
#include "hud.h"
#include "log.h"

#include <atomic>
#include <cstdio>
#include <cstring>

namespace probe {
namespace {

const DWORD kPerFrameCamSet = 0x004F3A1F;  // retorno do CamSet do update por quadro
const int kTraceFrames = 2, kMaxBlocksPerPhase = 16, kMaxKindLinesPerSecond = 10;

std::atomic<bool> g_request{false};
bool g_pickLog = false;  // [Debug] PickLog
int g_frames = 0;  // quadros que faltam tracar
long g_draws = 0, g_prims = 0, g_views = 0, g_projs = 0;  // desde a ultima linha do traco
int g_blocks = 0;  // blocos de constantes ja escritos na fase atual (desde a ultima funcao do jogo)
float g_lastBlock[16];
UINT g_lastReg = ~0u;
const BYTE* g_cam = nullptr;
bool g_inFlush = false;  // entre o RenderFlush e o EndAndPresent (#40)
int g_flushDraws = 0;    // desenhos detalhados nesta fase
const int kMaxFlushDraws = 40;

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

// #40: um desenho da camada 2D em detalhe. Primeiro vertice: do ponteiro (UP) ou do stream 0 (Lock so
// leitura; num buffer WRITEONLY o valor pode vir errado, mas a chamada nao falha).
void LogFlushDraw(Dev d, const char* call, D3DPRIMITIVETYPE t, UINT prims, UINT first, const void* up,
                  UINT upStride) {
    if (!Tracing() || !g_inFlush || g_flushDraws >= kMaxFlushDraws) return;
    ++g_flushDraws;
    FlushDraws();
    DWORD fvf = 0;
    d->GetFVF(&fvf);
    IDirect3DVertexShader9* vs = nullptr;
    d->GetVertexShader(&vs);
    IDirect3DVertexDeclaration9* decl = nullptr;
    d->GetVertexDeclaration(&decl);
    IDirect3DBaseTexture9* tex = nullptr;
    d->GetTexture(0, &tex);
    UINT tw = 0, th = 0;
    if (tex && tex->GetType() == D3DRTYPE_TEXTURE) {
        D3DSURFACE_DESC td{};
        if (SUCCEEDED(static_cast<IDirect3DTexture9*>(tex)->GetLevelDesc(0, &td))) {
            tw = td.Width;
            th = td.Height;
        }
    }
    D3DVIEWPORT9 vp{};
    d->GetViewport(&vp);
    DWORD blend = 0, zen = 0;
    d->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    d->GetRenderState(D3DRS_ZENABLE, &zen);
    UINT stride = upStride, offset = 0;
    IDirect3DVertexBuffer9* vb = nullptr;
    if (!up) d->GetStreamSource(0, &vb, &offset, &stride);
    Log("tr:   2d %s tipo=%d prims=%u inicio=%u fvf=0x%lx vs=%p decl=%p tex=%p %ux%u stride=%u "
        "vp=%lu,%lu %lux%lu blend=%lu z=%lu hud=%d",
        call, t, prims, first, fvf, vs, decl, tex, tw, th, stride, vp.X, vp.Y, vp.Width, vp.Height, blend,
        zen, hud::Active());
    float v[8] = {};
    int n = stride >= 4 ? static_cast<int>(stride / 4) : 0;
    if (n > 8) n = 8;
    bool got = false;
    if (up && n) {
        __try {
            memcpy(v, up, n * sizeof(float));
            got = true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    } else if (vb && n) {
        void* p = nullptr;
        const UINT at = offset + first * stride;
        if (SUCCEEDED(vb->Lock(at, stride, &p, D3DLOCK_READONLY)) && p) {
            __try {
                memcpy(v, p, n * sizeof(float));
                got = true;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
            vb->Unlock();
        }
    }
    if (got) LogFloats("2d vertice0", v, n);
    if (vb) vb->Release();
    if (tex) tex->Release();
    if (decl) decl->Release();
    if (vs) vs->Release();
}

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
    LogFlushDraw(d, "Draw", t, prims, start, nullptr, 0);
    CountDraw(prims);
    return oDraw(d, t, start, prims);
}
HRESULT STDMETHODCALLTYPE hkDrawIndexed(Dev d, D3DPRIMITIVETYPE t, INT base, UINT minIndex, UINT verts,
                                        UINT start, UINT prims) {
    LogFlushDraw(d, "DrawIndexed", t, prims, base > 0 ? base + minIndex : minIndex, nullptr, 0);
    CountDraw(prims);
    return oDrawIndexed(d, t, base, minIndex, verts, start, prims);
}
HRESULT STDMETHODCALLTYPE hkDrawUp(Dev d, D3DPRIMITIVETYPE t, UINT prims, const void* v, UINT stride) {
    LogFlushDraw(d, "DrawUP", t, prims, 0, v, stride);
    CountDraw(prims);
    return oDrawUp(d, t, prims, v, stride);
}
HRESULT STDMETHODCALLTYPE hkDrawIndexedUp(Dev d, D3DPRIMITIVETYPE t, UINT minIndex, UINT verts, UINT prims,
                                          const void* idx, D3DFORMAT fmt, const void* v, UINT stride) {
    LogFlushDraw(d, "DrawIndexedUP", t, prims, minIndex, v, stride);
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

void Load(HMODULE self) {
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(self, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    char* dot = strrchr(path, '.');
    if (!dot || dot + 5 > path + MAX_PATH) return;
    strcpy_s(dot, path + MAX_PATH - dot, ".ini");
    g_pickLog = GetPrivateProfileIntA("Debug", "PickLog", 0, path) != 0;
    Log("depuracao: PickLog=%d", g_pickLog);
}

void HookDevice(IDirect3DDevice9* dev) {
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
    // a fase do flush vai ate o proximo evento (EndAndPresent, ou a 2a passada do estereo)
    g_inFlush = !strcmp(name, "RenderFlush");
    if (g_inFlush) g_flushDraws = 0;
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

void Transform(D3DTRANSFORMSTATETYPE t, const D3DMATRIX* m) {
    if (!Tracing()) return;
    if (t == D3DTS_VIEW) ++g_views;
    if (t == D3DTS_PROJECTION) ++g_projs;
    if (g_inFlush && m && g_flushDraws < kMaxFlushDraws) {
        FlushDraws();
        char what[32];
        snprintf(what, sizeof(what), "2d SetTransform %d", t);
        LogFloats(what, &m->_11, 16);
    }
}

// Elementos da interface (stillframe): nome em +1, visivel em +0x44A, x/y em +0x410/+0x414, largura e
// altura em +0x420/+0x428, grupo no bit 5 de +0x11C (leitura de 0x4D4A30, 0x4D1130 e 0x4CE440).
void ElementName(const BYTE* e, char* out, int n) {
    int i = 0;
    __try {
        for (; i < n - 1; ++i) {
            const char c = static_cast<char>(e[1 + i]);
            if (c < 32 || c > 126) break;
            out[i] = c;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    out[i] = 0;
}

void GuiElements(const BYTE* ctx, int group) {
    if (!Tracing() || !g_inFlush) return;
    __try {
        const int count = *reinterpret_cast<const int*>(ctx + 0x40);
        const BYTE* const* list = *reinterpret_cast<const BYTE* const* const*>(ctx + 0x38);
        int shown = 0;
        for (int i = 0; i < count && i < 4096; ++i) {
            const BYTE* e = list[i];
            if (!e || !e[0x44A]) continue;
            const DWORD flags = *reinterpret_cast<const DWORD*>(e + 0x11C);
            if (static_cast<int>((flags >> 5) & 1) != group) continue;
            if (++shown > 40) break;
            char name[64];
            ElementName(e, name, sizeof(name));
            const float* f = reinterpret_cast<const float*>(e);
            Log("tr:   2d elemento %p \"%s\" x=%.1f y=%.1f w=%.1f h=%.1f flags=0x%lx", e, name, f[0x410 / 4],
                f[0x414 / 4], f[0x420 / 4], f[0x428 / 4], flags);
        }
        Log("tr:   2d grupo %d: %d elementos, %d visiveis", group, count, shown);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("tr:   2d grupo %d: lista ilegivel", group);
    }
}

// Texto posto num elemento: variavel do jogo com o tipo em +0x48 e o valor em +0x40 (3 = texto largo).
// Sempre registra (com teto): e por aqui que a legenda chega.
void SetText(const BYTE* elem, const BYTE* var) {
    static int lines = 0;
    if (lines >= 2000) return;
    ++lines;
    char name[64], text[240];
    ElementName(elem, name, sizeof(name));
    int type = -1, n = 0;
    __try {
        type = *reinterpret_cast<const int*>(var + 0x48);
        if (type == 3) {
            const wchar_t* w = *reinterpret_cast<const wchar_t* const*>(var + 0x40);
            for (; w && w[n] && n < static_cast<int>(sizeof(text)) - 1; ++n)
                text[n] = w[n] < 32 ? ' ' : (w[n] < 127 ? static_cast<char>(w[n]) : '?');
        } else if (type == 2) {
            const char* c = *reinterpret_cast<const char* const*>(var + 0x40);
            for (; c && c[n] && n < static_cast<int>(sizeof(text)) - 1; ++n) text[n] = c[n] < 32 ? ' ' : c[n];
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    text[n] = 0;
    Log("texto: \"%s\" tipo=%d \"%s\"", name, type, text);
}

void FlushPart(const char* name, DWORD arg) {
    if (!Tracing() || !g_inFlush) return;
    FlushDraws();
    Log("tr:   2d parte %s arg=%lu", name, arg);
}


// ---------------------------------------------------------------- picking (#39)
// [Debug] PickLog=1: replica de leitura do handler 0x5d1480 (getActionModel): global 0x7da260 ->
// cena corrente -> campo +0x3a0. So le. Roda na thread do jogo, no Present, uma vez por 100 ms.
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

void OnPresent() {
    if (g_pickLog) PickSample();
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
