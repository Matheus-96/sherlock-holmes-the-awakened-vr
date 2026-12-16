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

// Copia do backbuffer que o jogo faz no comeco do quadro: quem a le decide se um olho vaza no outro.
bool g_frameStart = false;  // entre o Present e o primeiro BeginScene
IDirect3DSurface9* g_copySurf = nullptr;  // so para comparar ponteiros, sem referencia
IDirect3DBaseTexture9* g_copyTex = nullptr;
struct CopyUse {
    long made, sampled, stretched;
    DWORD stage;
} g_copy;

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
HRESULT(STDMETHODCALLTYPE* oSetTexture)(Dev, DWORD, IDirect3DBaseTexture9*);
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

void WatchCopy(Dev d, IDirect3DSurface9* src, IDirect3DSurface9* dst) {
    IDirect3DSurface9* back = nullptr;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back))) return;
    back->Release();
    if (src != back || !dst) return;
    ++g_copy.made;
    if (dst == g_copySurf) return;
    g_copySurf = dst;
    IDirect3DTexture9* tex = nullptr;
    const HRESULT hr = dst->GetContainer(__uuidof(IDirect3DTexture9), reinterpret_cast<void**>(&tex));
    g_copyTex = SUCCEEDED(hr) ? tex : nullptr;
    if (g_copyTex) tex->Release();
    Log("copia: destino=%p textura=%p (GetContainer 0x%08lx)", dst, g_copyTex, hr);
}

HRESULT STDMETHODCALLTYPE hkSetTexture(Dev d, DWORD stage, IDirect3DBaseTexture9* tex) {
    if (tex && tex == g_copyTex) {
        ++g_copy.sampled;
        g_copy.stage = stage;
    }
    return oSetTexture(d, stage, tex);
}

HRESULT STDMETHODCALLTYPE hkStretch(Dev d, IDirect3DSurface9* src, const RECT* sr, IDirect3DSurface9* dst,
                                    const RECT* dr, D3DTEXTUREFILTERTYPE f) {
    if (g_copySurf && src == g_copySurf) {
        ++g_copy.stretched;
    }
    if (g_frameStart) WatchCopy(d, src, dst);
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
    g_frameStart = false;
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

// Linha "copia:" quando a copia passa a ser lida ou deixa de ser, e a cada 2 s enquanto e lida.
void ReportCopy() {
    static CopyUse sum{};
    static long inGame = 0, inScreen = 0;  // leituras em quadros com e sem CamSet do update
    static bool lastRead = false;
    static ULONGLONG since = 0;
    static int lines = 0;
    sum.made += g_copy.made;
    sum.sampled += g_copy.sampled;
    sum.stretched += g_copy.stretched;
    // so quadro com CamSet seria desenhado duas vezes: e nele que um olho vazaria no outro
    (g_now.cam ? inGame : inScreen) += g_copy.sampled + g_copy.stretched;
    if (g_copy.sampled) sum.stage = g_copy.stage;
    const bool read = g_copy.sampled || g_copy.stretched;
    g_copy = CopyUse{};
    const ULONGLONG now = GetTickCount64();
    if (read == lastRead && now - since < (read ? 2000u : 10000u)) return;
    if (lines >= 300 || (!sum.made && !sum.sampled && !sum.stretched)) return;
    ++lines;
    int mode = -1;
    __try {
        mode = *reinterpret_cast<const int*>(0x007DA1B8);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    Log("copia: lendo=%d modo=%d feitas=%ld SetTexture=%ld (estagio %lu) StretchRect=%ld em_jogo=%ld em_tela=%ld",
        read, mode, sum.made, sum.sampled, sum.stage, sum.stretched, inGame, inScreen);
    lastRead = read;
    since = now;
    sum = CopyUse{};
    inGame = inScreen = 0;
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

void HookDevice(IDirect3DDevice9* dev) {
    HookSlot(dev, 34, "Device::StretchRect", hkStretch, &oStretch);
    HookSlot(dev, 37, "Device::SetRenderTarget", hkSetRt, &oSetRt);
    HookSlot(dev, 39, "Device::SetDepthStencilSurface", hkSetDs, &oSetDs);
    HookSlot(dev, 41, "Device::BeginScene", hkBegin, &oBegin);
    HookSlot(dev, 42, "Device::EndScene", hkEnd, &oEnd);
    HookSlot(dev, 43, "Device::Clear", hkClear, &oClear);
    HookSlot(dev, 47, "Device::SetViewport", hkViewport, &oViewport);
    HookSlot(dev, 65, "Device::SetTexture", hkSetTexture, &oSetTexture);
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

void OnPresent() {
    g_frameStart = false;  // o StretchRect da entrega ao headset, em seguida, nao e a copia do jogo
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
    ReportCopy();  // antes de WatchKind, que zera o que o quadro contem
    WatchKind();
}

void AfterPresent() { g_frameStart = true; }

}  // namespace probe
