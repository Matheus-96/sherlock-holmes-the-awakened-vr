// Hooks de camera e Present (#17-#19, #38). Entrega ao headset em xr.cpp; vista pela cabeca em head.cpp.
// Enderecos validos apenas para o game.exe de SHA-1 kExeSha1 (docs/00-descoberta.md).
#include <windows.h>
#include <wincrypt.h>
#include <d3d9.h>
#include <intrin.h>
#include <share.h>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <MinHook.h>

#include "body.h"
#include "hud.h"
#include "controls.h"
#include "head.h"
#include "inputprobe.h"
#include "log.h"
#include "probe.h"
#include "xr.h"

// ---------------------------------------------------------------- log
static CRITICAL_SECTION g_logLock;
static FILE* g_log = nullptr;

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

bool Hook(const char* name, void* target, void* detour, void** original);

namespace {

const char kExeSha1[] = "68cd30df543a5003809605e7108e17e3594459da";

void LoadVideoIni(HMODULE self, int* fpsLimit) {
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(self, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    char* dot = strrchr(path, '.');
    if (!dot || dot + 5 > path + MAX_PATH) return;
    strcpy_s(dot, path + MAX_PATH - dot, ".ini");
    *fpsLimit = GetPrivateProfileIntA("Video", "FpsLimit", 72, path);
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

// ---------------------------------------------------------------- estado do jogo (#19)
// Modo de camera do jogo e controller do personagem, lidos da memoria (docs/03-plugin-log.md 3.3).
const char* const kModeNames[] = {"Observer",   "Game",      "Dialog", "DialogCursor",
                                  "Fixed",      "Movie",     "Stillframe", "Editor",
                                  "EditorFly",  "2d",        "3d",     "Player"};
struct GameState {
    int mode;       // 0x7DA1B8
    DWORD flags;    // 0x7DA1AC; bit 0x10 = blender de camera ativo (forca o modo 11)
    int camSource;  // camera+0x3CC (10 = segue o modo global)
    int source;     // fonte do transform efetiva (tabela 0x65BF5C)
    float ratio;    // camera+0x224
    bool hasPlayer;
    float pos[3], dist, eye;  // controller +0x00, +0x0C, +0x58
    float rot[4];             // controller +0x3C (quaternion)
};

bool ReadGameState(const BYTE* cam, GameState* g) {
    *g = GameState{};
    __try {
        g->mode = *reinterpret_cast<const int*>(0x007DA1B8);
        g->flags = *reinterpret_cast<const DWORD*>(0x007DA1AC);
        g->camSource = *reinterpret_cast<const int*>(cam + 0x3CC);
        g->ratio = *reinterpret_cast<const float*>(cam + 0x224);
        g->source = g->camSource;
        int effective = (g->flags & 0x10) ? 11 : g->mode;
        if (g->camSource == 10 && effective >= 0 && effective < 12)
            g->source = reinterpret_cast<const int*>(0x0065BF5C)[effective];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    __try {
        const BYTE* root = *reinterpret_cast<const BYTE* const*>(0x007DA290);
        const float* c = root ? *reinterpret_cast<const float* const*>(root + 0x14) : nullptr;
        if (c) {
            memcpy(g->pos, c, sizeof(g->pos));
            g->dist = c[3];
            g->eye = c[0x58 / 4];
            memcpy(g->rot, c + 0x3C / 4, sizeof(g->rot));
            g->hasPlayer = true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return true;
}

const char* ModeName(int mode) { return mode >= 0 && mode < 12 ? kModeNames[mode] : "?"; }

// ---------------------------------------------------------------- amostra do segundo
// Escrita pela thread do jogo nos hooks, lida e zerada pela SummaryThread.
struct CallerCount {
    DWORD ret;
    long count;
};
struct Sample {
    const BYTE* cam;  // ultima camera vista no CamSet
    float xf[12];     // transform 3x4 passado ao CamSet: 3 linhas de base + posicao
    CallerCount callers[8];
    long frames;
    double minFrameMs, maxFrameMs;
    D3DMATRIX view, proj;  // ultima VIEW nao identidade e ultima PROJECTION em perspectiva
    bool hasView;
    long projCount;
    float minFovY, maxFovY;
    GameState game;  // do mesmo quadro que xf
    bool hasGame;
};
CRITICAL_SECTION g_sampleLock;
Sample g_sample;
LARGE_INTEGER g_qpcFreq;

double MsBetween(const LARGE_INTEGER& a, const LARGE_INTEGER& b) {
    return (b.QuadPart - a.QuadPart) * 1000.0 / g_qpcFreq.QuadPart;
}

float Degrees(float rad) { return rad * 57.2957795f; }

void SampleFrame() {
    static LARGE_INTEGER last = {};
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (last.QuadPart) {
        double ms = MsBetween(last, now);
        EnterCriticalSection(&g_sampleLock);
        if (!g_sample.frames || ms < g_sample.minFrameMs) g_sample.minFrameMs = ms;
        if (ms > g_sample.maxFrameMs) g_sample.maxFrameMs = ms;
        ++g_sample.frames;
        LeaveCriticalSection(&g_sampleLock);
    }
    last = now;
}

void SampleCamSet(const void* cam, const void* transform, DWORD ret) {
    float xf[12];
    __try {
        memcpy(xf, transform, sizeof(xf));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    GameState game;
    bool hasGame = ReadGameState(static_cast<const BYTE*>(cam), &game);
    EnterCriticalSection(&g_sampleLock);
    g_sample.game = game;
    g_sample.hasGame = hasGame;
    g_sample.cam = static_cast<const BYTE*>(cam);
    memcpy(g_sample.xf, xf, sizeof(xf));
    for (CallerCount& c : g_sample.callers) {
        if (c.ret && c.ret != ret) continue;
        c.ret = ret;
        ++c.count;
        break;
    }
    LeaveCriticalSection(&g_sampleLock);
}

// Linha no quadro em que o modo/fonte muda (marca dialogo, cutscene, inventario) e em que a
// projecao propria da camera (+0x19C) muda de forma. So chamada no CamSet do update por quadro.
void WatchCamera(const BYTE* cam) {
    GameState g;
    if (!ReadGameState(cam, &g)) return;
    static int lastMode = -1, lastCamSource = -1, lastSource = -1;
    static DWORD lastBlend = 0;
    static bool lastRatio = false;
    bool ratio = g.ratio > 0;
    if (g.mode != lastMode || g.camSource != lastCamSource || g.source != lastSource ||
        (g.flags & 0x10) != lastBlend || ratio != lastRatio) {
        lastMode = g.mode;
        lastCamSource = g.camSource;
        lastSource = g.source;
        lastBlend = g.flags & 0x10;
        lastRatio = ratio;
        Log("modo: %s(%d) fonte=%d cam3cc=%d blender=%d ratio224=%.4f", ModeName(g.mode), g.mode,
            g.source, g.camSource, lastBlend != 0, g.ratio);
    }
    __try {
        const float* m = reinterpret_cast<const float*>(cam + 0x19C);
        static float last[4];
        float now[4] = {m[10], m[11], m[14], m[15]};
        if (memcmp(now, last, sizeof(now)) != 0) {
            memcpy(last, now, sizeof(now));
            Log("proj19c: _11=%.4f _22=%.4f _33=%.6f _34=%.1f _43=%.6f _44=%.1f near=%.4f far=%.2f",
                m[0], m[5], m[10], m[11], m[14], m[15],
                *reinterpret_cast<const float*>(0x007D3D94),
                *reinterpret_cast<const float*>(0x007D3D90));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void SampleTransform(D3DTRANSFORMSTATETYPE t, const D3DMATRIX& m) {
    if (t == D3DTS_VIEW) {
        bool identity = m._11 == 1 && m._22 == 1 && m._33 == 1 && !m._41 && !m._42 && !m._43;
        if (identity) return;
        EnterCriticalSection(&g_sampleLock);
        g_sample.view = m;
        g_sample.hasView = true;
        LeaveCriticalSection(&g_sampleLock);
    } else if (t == D3DTS_PROJECTION && m._44 == 0 && m._22 != 0) {  // so perspectiva
        float fovY = Degrees(2 * atanf(1 / fabsf(m._22)));
        EnterCriticalSection(&g_sampleLock);
        g_sample.proj = m;
        if (!g_sample.projCount || fovY < g_sample.minFovY) g_sample.minFovY = fovY;
        if (fovY > g_sample.maxFovY) g_sample.maxFovY = fovY;
        ++g_sample.projCount;
        LeaveCriticalSection(&g_sampleLock);
    }
}

// Uma linha de contadores por segundo; "cam" e "d3d" so quando houve dado no segundo.
void LogSecond(double seconds) {
    EnterCriticalSection(&g_sampleLock);
    Sample s = g_sample;
    g_sample = Sample{};
    LeaveCriticalSection(&g_sampleLock);

    long n[kCounters];
    char line[512];
    int len = 0;
    for (int i = 0; i < kCounters; ++i) {
        n[i] = InterlockedExchange(&g_count[i], 0);
        len += snprintf(line + len, sizeof(line) - len, " %s=%ld", kCounterNames[i], n[i]);
    }
    Log("s: dt=%.3f fps=%.1f frame=%.1f/%.1fms%s", seconds, n[kPresentDevice] / seconds,
        s.minFrameMs, s.maxFrameMs, line);

    if (s.cam) {
        float fov = 0, ratio = 0;
        __try {
            fov = *reinterpret_cast<const float*>(s.cam + 0x220);
            ratio = *reinterpret_cast<const float*>(s.cam + 0x224);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        len = 0;
        line[0] = 0;
        for (const CallerCount& c : s.callers)
            if (c.ret)
                len += snprintf(line + len, sizeof(line) - len, " %08lX:%ld", c.ret, c.count);
        const float* x = s.xf;
        Log("cam: %p pos=(%.2f %.2f %.2f) base=(%.3f %.3f %.3f)(%.3f %.3f %.3f)(%.3f %.3f %.3f) "
            "fov220=%.3f ratio224=%.4f chamadores=%s",
            s.cam, x[9], x[10], x[11], x[0], x[1], x[2], x[3], x[4], x[5], x[6], x[7], x[8], fov,
            ratio, line);
    }

    if (s.cam && s.hasGame) {
        const GameState& g = s.game;
        len = snprintf(line, sizeof(line), " modo=%s(%d) fonte=%d", ModeName(g.mode), g.mode,
                       g.source);
        if (g.hasPlayer)
            snprintf(line + len, sizeof(line) - len,
                     " pos=(%.3f %.3f %.3f) olho=%.3f dist=%.3f cam-pos=(%.3f %.3f %.3f)"
                     " rot=(%.4f %.4f %.4f %.4f)", g.pos[0],
                     g.pos[1], g.pos[2], g.eye, g.dist, s.xf[9] - g.pos[0], s.xf[10] - g.pos[1],
                     s.xf[11] - g.pos[2], g.rot[0], g.rot[1], g.rot[2], g.rot[3]);
        Log("jogo:%s", line);
    }

    if (s.projCount || s.hasView) {
        len = 0;
        line[0] = 0;
        if (s.projCount)
            len += snprintf(line + len, sizeof(line) - len,
                            " fovY=%.3f (min %.3f max %.3f) aspect=%.4f _33=%.6f _34=%.1f _43=%.6f",
                            Degrees(2 * atanf(1 / fabsf(s.proj._22))), s.minFovY, s.maxFovY,
                            s.proj._22 / s.proj._11, s.proj._33, s.proj._34, s.proj._43);
        if (s.hasView) {
            const D3DMATRIX& v = s.view;  // posicao = -t * transposta(R)
            len += snprintf(line + len, sizeof(line) - len,
                            " viewz=(%.3f %.3f %.3f) viewpos=(%.2f %.2f %.2f)", v._13, v._23, v._33,
                            -(v._41 * v._11 + v._42 * v._12 + v._43 * v._13),
                            -(v._41 * v._21 + v._42 * v._22 + v._43 * v._23),
                            -(v._41 * v._31 + v._42 * v._32 + v._43 * v._33));
        }
        Log("d3d:%s", line);
    }
}

// F11 grava "MARK n" no log, para o usuario marcar cada passo do roteiro.
DWORD WINAPI MarkThread(void*) {
    int n = 0;
    bool down = false;
    for (;;) {
        Sleep(50);
        bool now = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
        if (now && !down) {
            Log("MARK %d", ++n);
            probe::Request();  // traco do que esta na tela agora (#38)
            xr::RequestDump();
        }
        down = now;
    }
}

DWORD WINAPI SummaryThread(void*) {
    LARGE_INTEGER last, now;
    QueryPerformanceCounter(&last);
    for (;;) {
        Sleep(1000);
        QueryPerformanceCounter(&now);
        LogSecond(MsBetween(last, now) / 1000);
        head::LogSecond();
        inputprobe::LogSecond();
        body::LogSecond();
        hud::LogSecond();
        last = now;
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

void __cdecl OnCamSet(Regs* r) {
    Count(kCamSet);
    SampleCamSet(reinterpret_cast<const void*>(r->eax), reinterpret_cast<const void*>(r->edx),
                 r->ret);
    probe::CamSet(reinterpret_cast<const BYTE*>(r->eax), r->ret);
    if (r->ret == 0x004F3A1F) WatchCamera(reinterpret_cast<const BYTE*>(r->eax));
    SeeCamera(reinterpret_cast<const void*>(r->eax), "CamSet", reinterpret_cast<const void*>(r->ret));
    // o popad do detour leva este EDX para o CamSet, que le o transform uma vez so (0x4F35D2).
    // Acima do retorno esta o argumento de pilha: um ponteiro para o tempo do quadro.
    r->edx = reinterpret_cast<DWORD>(
        head::CamSet(reinterpret_cast<BYTE*>(r->eax), reinterpret_cast<const float*>(r->edx), r->ret,
                     reinterpret_cast<const double*>((&r->ret)[1])));
}
void __cdecl OnCamApply(const Regs* r) {
    Count(kCamApply);
    SeeCamera(reinterpret_cast<const void*>(r->eax), "CamApply", reinterpret_cast<const void*>(r->ret));
}
void __cdecl OnRenderScene(const Regs* r) {
    Count(kRenderScene);
    probe::Event("RenderScene", r->eax, r->ret);
}
// Funcoes do caminho de render (#38): so registram a chamada.
#define EVENT_HANDLER(name) \
    void __cdecl On##name(const Regs* r) { probe::Event(#name, r->eax, r->ret); }
EVENT_HANDLER(RenderReflect)
EVENT_HANDLER(RenderContexts)
EVENT_HANDLER(RenderShadow)
void __cdecl OnRenderWorld(const Regs* r) {
    probe::Event("RenderWorld", r->eax, r->ret);
    head::RenderWorld();
}
EVENT_HANDLER(RenderFlush)
EVENT_HANDLER(EndAndPresent)
// #40, sonda: 0x4C7500 descarrega a fila de desenho (EBX); so registra dentro do RenderFlush.
void __cdecl OnQueueFlush(const Regs* r) { probe::FlushPart("fila", r->ebx); }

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
GAME_DETOUR(RenderReflect, OnRenderReflect)
GAME_DETOUR(RenderContexts, OnRenderContexts)
GAME_DETOUR(RenderShadow, OnRenderShadow)
GAME_DETOUR(RenderWorld, OnRenderWorld)
GAME_DETOUR(RenderFlush, OnRenderFlush)
GAME_DETOUR(EndAndPresent, OnEndAndPresent)

// #40: 0x4CE440, setText de um elemento 2D a partir de uma variavel: thiscall (elemento em ECX), argumentos
// (variavel, tamanho da fonte, nome da fonte), ret 0xC. A legenda do gameplay chega por aqui (Lua
// quest_dialog_onPhraseStart -> image:setText).
using SetTextFn = char(__fastcall*)(void* elem, void* edx, void* var, int size, const char* font);
SetTextFn SetTextOrig = nullptr;
char __fastcall SetTextHook(void* elem, void* edx, void* var, int size, const char* font) {
    if (elem && var) {
        probe::SetText(static_cast<const BYTE*>(elem), static_cast<const BYTE*>(var));
        hud::OnSetText(static_cast<const BYTE*>(elem), static_cast<const BYTE*>(var));
    }
    return SetTextOrig(elem, edx, var, size, font);
}

// #40: 0x4D4A30(ctx, grupo), stdcall (ret 8), sem registradores de entrada: desenha a interface 2D. O
// grupo 1 vem antes da fila (composicao do pos-processo em tela cheia); o grupo 0 depois (mira, icone de
// acao, legendas). So o grupo 0 vai para o plano a frente da cabeca.
using GuiFlushFn = char(__stdcall*)(void* ctx, int group);
GuiFlushFn GuiFlushOrig = nullptr;
char __stdcall GuiFlushHook(void* ctx, int group) {
    probe::FlushPart("gui", group & 0xFF);
    probe::GuiElements(static_cast<const BYTE*>(ctx), group & 0xFF);
    const bool overlay = (group & 0xFF) == 0;
    if (overlay) hud::BeginOverlay(static_cast<const BYTE*>(ctx));
    const char r = GuiFlushOrig(ctx, group);
    if (overlay) hud::EndOverlay();
    probe::FlushPart("gui fim", group & 0xFF);
    return r;
}
GAME_DETOUR(QueueFlush, OnQueueFlush)

// ---------------------------------------------------------------- estereo (#38)
// Chamadas ao jogo com as convencoes dele: RenderFrame recebe o RenderCore em EAX; CamSet recebe a
// camera em EAX, o transform em EDX e um ponteiro de tempo na pilha (ret 4).
void* RenderFrameOrig = nullptr;
void* FovOrig = nullptr;
void* ProjectionOrig = nullptr;

__declspec(noinline) bool CallRenderFrame(void* core) {
    unsigned char ok = 0;
    __asm {
        mov eax, core
        call dword ptr [RenderFrameOrig]
        mov ok, al
    }
    return ok != 0;
}

__declspec(noinline) void CallCamSet(void* cam, const float* xf, const double* time) {
    __asm {
        mov ecx, time
        push ecx
        mov eax, cam
        mov edx, xf
        call dword ptr [CamSetOrig]
    }
}

const head::Engine kEngine = {CallRenderFrame, CallCamSet};

int __cdecl OnRenderFrame(void* core) {
    probe::Event("RenderFrame", reinterpret_cast<DWORD>(core), 0);
    body::BeginFrame();
    const int ok = head::RenderFrame(kEngine, core);
    body::EndFrame();
    return ok;
}

// RenderFrame nao tem argumentos de pilha e o chamador ignora os demais registradores volateis.
__declspec(naked) void RenderFrameDetour() {
    __asm {
        push ebx
        push esi
        push edi
        push ebp
        push eax
        call OnRenderFrame
        add esp, 4
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret
    }
}

// Direcao do passo do andar, um por tipo de personagem: componente em EAX, vetor de saida em ESI,
// sem argumentos na pilha. O original roda primeiro; o mod so gira a saida.
void* WalkAOrig = nullptr;
void* WalkBOrig = nullptr;
void __cdecl OnWalk(float* dir, int path) { head::WalkDirection(dir, path); }
#define WALK_DETOUR(name, path)                   \
    __declspec(naked) void name##Detour() {       \
        __asm { call dword ptr [name##Orig] }     \
        __asm { pushfd }                          \
        __asm { pushad }                          \
        __asm { cld }                             \
        __asm { push path }                       \
        __asm { push esi }                        \
        __asm { call OnWalk }                     \
        __asm { add esp, 8 }                      \
        __asm { popad }                           \
        __asm { popfd }                           \
        __asm { ret }                             \
    }
WALK_DETOUR(WalkA, 0)
WALK_DETOUR(WalkB, 1)

// 0x4F30E0: camera em EAX, dois argumentos de pilha (tempo, FOV em graus), ret 8.
void __cdecl OnBeforeFov(const BYTE* cam, float* fovDeg) { head::BeforeFov(cam, fovDeg); }
void __cdecl OnAfterFov() { head::AfterFov(); }
__declspec(naked) void FovDetour() {
    __asm {
        push ebp
        mov ebp, esp
        pushad
        lea ecx, [ebp + 12]
        push ecx
        push eax
        call OnBeforeFov
        add esp, 8
        popad
        push dword ptr [ebp + 12]
        push dword ptr [ebp + 8]
        call dword ptr [FovOrig]
        pushad
        call OnAfterFov
        popad
        pop ebp
        ret 8
    }
}

// 0x4F3440: camera em EBX, sem argumentos de pilha.
void __cdecl OnProjection(BYTE* cam) { head::AfterProjection(cam); }
__declspec(naked) void ProjectionDetour() {
    __asm {
        call dword ptr [ProjectionOrig]
        pushad
        push ebx
        call OnProjection
        add esp, 4
        popad
        ret
    }
}

// 0x4F4440 (#39): camera em ECX, objeto e zona na pilha, ret 8 = __fastcall com EDX sem uso. A mao
// decide no lugar do raio da camera e do centro da tela; senao, o original.
using PickFn = void(__fastcall*)(BYTE* cam, void* edx, BYTE* obj, int zone);
PickFn PickOrig = nullptr;
void __fastcall PickDetour(BYTE* cam, void* edx, BYTE* obj, int zone) {
    if (controls::PickZone(cam, obj, zone)) return;
    PickOrig(cam, edx, obj, zone);
}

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
    {"WalkA", 0x005866A0,
     {0x8B, 0x48, 0x50, 0x8B, 0x51, 0x34, 0x83, 0xEC, 0x2C, 0x57, 0x8B, 0xBA, 0x94, 0x00, 0x00, 0x00},
     WalkADetour, &WalkAOrig},
    {"WalkB", 0x00584AB0,
     {0x8B, 0x48, 0x60, 0x8B, 0x51, 0x28, 0x83, 0xEC, 0x2C, 0x57, 0x8B, 0xBA, 0x94, 0x00, 0x00, 0x00},
     WalkBDetour, &WalkBOrig},
    {"CamApply", 0x004F4DE0,
     {0x51, 0x8D, 0x90, 0x8C, 0x00, 0x00, 0x00, 0xE8, 0xC4, 0xE7, 0xFF, 0xFF, 0x8B, 0x15, 0x98, 0xA2},
     CamApplyDetour, &CamApplyOrig},
    {"RenderScene", 0x004AC3B0,
     {0x81, 0xEC, 0x94, 0x00, 0x00, 0x00, 0x53, 0x55, 0x56, 0x8B, 0xF0, 0x83, 0x7E, 0x0C, 0x00, 0x57},
     RenderSceneDetour, &RenderSceneOrig},
    {"SetFov", 0x004F30E0,
     {0xD9, 0x44, 0x24, 0x08, 0x53, 0xD8, 0x1D, 0x08, 0x5F, 0x69, 0x00, 0x8B, 0xD8, 0xDF, 0xE0, 0xF6},
     FovDetour, &FovOrig},
    {"SetProjection", 0x004F3440,
     {0x8B, 0x83, 0x1C, 0x02, 0x00, 0x00, 0x83, 0xEC, 0x40, 0x83, 0xE8, 0x01, 0x56, 0x57, 0x74, 0x20},
     ProjectionDetour, &ProjectionOrig},
    {"RenderFrame", 0x00447F80,
     {0x53, 0x56, 0x57, 0x8B, 0x3D, 0x98, 0xA2, 0x7D, 0x00, 0x81, 0xC7, 0x10, 0x01, 0x00, 0x00, 0x83},
     RenderFrameDetour, &RenderFrameOrig},
    {"RenderReflect", 0x004F2DF0,
     {0x51, 0x8B, 0x0D, 0x98, 0xA2, 0x7D, 0x00, 0x8B, 0x81, 0x04, 0x01, 0x00, 0x00, 0x8D, 0x14, 0x80},
     RenderReflectDetour, &RenderReflectOrig},
    {"RenderContexts", 0x00446540,
     {0x83, 0xEC, 0x30, 0x53, 0x55, 0x8B, 0x6C, 0x24, 0x3C, 0x56, 0x8B, 0x35, 0x94, 0xA2, 0x7D, 0x00},
     RenderContextsDetour, &RenderContextsOrig},
    {"RenderShadow", 0x004EBC50,
     {0x8B, 0x0D, 0x98, 0xA2, 0x7D, 0x00, 0x83, 0xEC, 0x24, 0x53, 0x8B, 0xD8, 0x8B, 0x81, 0x04, 0x01},
     RenderShadowDetour, &RenderShadowOrig},
    {"RenderWorld", 0x00447CC0,
     {0xA1, 0xB8, 0xA1, 0x7D, 0x00, 0x83, 0xEC, 0x4C, 0x80, 0xB8, 0x08, 0x59, 0x66, 0x00, 0x00, 0x53},
     RenderWorldDetour, &RenderWorldOrig},
    {"RenderFlush", 0x00447F30,
     {0x8B, 0x86, 0x78, 0x01, 0x00, 0x00, 0xF6, 0x00, 0x01, 0x53, 0x74, 0x0B, 0x8B, 0x40, 0x04, 0x6A},
     RenderFlushDetour, &RenderFlushOrig},
    {"PickZone", 0x004F4440,
     {0x6A, 0xFF, 0x68, 0x98, 0x59, 0x65, 0x00, 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00, 0x50, 0x64, 0x89},
     reinterpret_cast<void*>(PickDetour), reinterpret_cast<void**>(&PickOrig)},
    {"EndAndPresent", 0x0043B0A0,
     {0x83, 0xEC, 0x10, 0x57, 0x8B, 0xF8, 0x83, 0xBF, 0xB0, 0x04, 0x00, 0x00, 0x00, 0x74, 0x2A, 0x8B},
     EndAndPresentDetour, &EndAndPresentOrig},
    {"GuiFlush", 0x004D4A30,
     {0x83, 0xEC, 0x4C, 0x53, 0x55, 0x8B, 0x6C, 0x24, 0x58, 0x83, 0x7D, 0x40, 0x00, 0x56, 0x57, 0x0F},
     reinterpret_cast<void*>(GuiFlushHook), reinterpret_cast<void**>(&GuiFlushOrig)},
    {"SetText", 0x004CE440,
     {0x6A, 0xFF, 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00, 0x68, 0x7B, 0x62, 0x65, 0x00, 0x50, 0x8B, 0x44},
     reinterpret_cast<void*>(SetTextHook), reinterpret_cast<void**>(&SetTextOrig)},
    {"QueueFlush", 0x004C7500,
     {0x83, 0xEC, 0x0C, 0x83, 0x7B, 0x2C, 0xFF, 0x0F, 0x84, 0xD6, 0x02, 0x00, 0x00, 0x8B, 0x43, 0x28},
     QueueFlushDetour, &QueueFlushOrig},
};

// Encerra o OpenXR enquanto as threads ainda existem (no DLL_PROCESS_DETACH ja seria tarde).
using ExitProcessFn = void(WINAPI*)(UINT);
ExitProcessFn oExitProcess;
void WINAPI hkExitProcess(UINT code) {
    Log("ExitProcess(%u)", code);
    xr::Shutdown();
    oExitProcess(code);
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
    controls::Init();  // le as tabelas de teclas do proprio game.exe
    for (const GameHook& h : kGameHooks) {
        void* target = reinterpret_cast<void*>(h.address);
        if (memcmp(target, h.prologue, sizeof(h.prologue)) != 0) {
            Log("hook %s: prologo em %p nao confere, pulado", h.name, target);
            continue;
        }
        Hook(h.name, target, h.detour, h.original);
    }
    body::Install();  // opcional: so com [Body] Show=1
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
using SetGammaRampFn = void(STDMETHODCALLTYPE*)(IDirect3DDevice9*, UINT, DWORD, const D3DGAMMARAMP*);
SetGammaRampFn oSetGammaRamp;
CreateD3D9Fn oCreateD3D9;

void LogParams(const char* what, const D3DPRESENT_PARAMETERS& p) {
    Log("%s: %ux%u fmt=%d buffers=%u msaa=%d swap=%d janela=%p windowed=%d depth=%d/%d flags=0x%lx "
        "hz=%u interval=0x%x",
        what, p.BackBufferWidth, p.BackBufferHeight, p.BackBufferFormat, p.BackBufferCount,
        p.MultiSampleType, p.SwapEffect, p.hDeviceWindow, p.Windowed, p.EnableAutoDepthStencil,
        p.AutoDepthStencilFormat, p.Flags, p.FullScreen_RefreshRateInHz, p.PresentationInterval);
}

// Limite de quadros ([Video] FpsLimit, 0 = sem limite). Com ele o vsync do jogo sai (ForceInterval):
// os dois juntos, a 72 e 75 Hz, alternariam esperas.
int g_fpsLimit = 72;

void LimitFps() {
    if (g_fpsLimit <= 0) return;
    static HANDLE timer = CreateWaitableTimerExA(
        nullptr, nullptr, 0x00000002 /* HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    static LONGLONG next = 0;
    const LONGLONG period = g_qpcFreq.QuadPart / g_fpsLimit;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (now.QuadPart > next + period) next = now.QuadPart;  // atrasou (carga): nao tenta recuperar
    next += period;
    for (;;) {
        QueryPerformanceCounter(&now);
        const double ms = (next - now.QuadPart) * 1000.0 / g_qpcFreq.QuadPart;
        if (ms <= 0) break;
        if (ms > 1.5 && timer) {
            LARGE_INTEGER due;
            due.QuadPart = -static_cast<LONGLONG>((ms - 1.0) * 10000);
            if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
                WaitForSingleObject(timer, 100);
        } else {
            YieldProcessor();
        }
    }
}

// Copia dos parametros com o vsync desligado quando o limite do mod esta ativo.
D3DPRESENT_PARAMETERS ForceInterval(const D3DPRESENT_PARAMETERS& p) {
    D3DPRESENT_PARAMETERS out = p;
    if (g_fpsLimit > 0) out.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    return out;
}

HRESULT STDMETHODCALLTYPE hkPresent(IDirect3DDevice9* d, const RECT* s, const RECT* dst, HWND w,
                                    const RGNDATA* r) {
    Count(kPresentDevice);
    SampleFrame();
    probe::OnPresent();
    controls::OnPresent();
    xr::OnPresent(d, head::EndFrame());
    HRESULT hr = oPresent(d, s, dst, w, r);
    LimitFps();  // depois do Present: o proximo quadro (e a pose dele) comeca o mais tarde possivel
    static HRESULT last = S_OK;
    if (hr != last) Log("Present -> 0x%08lx", last = hr);
    return hr;
}
HRESULT STDMETHODCALLTYPE hkChainPresent(IDirect3DSwapChain9* c, const RECT* s, const RECT* dst,
                                         HWND w, const RGNDATA* r, DWORD f) {
    Count(kPresentChain);
    return oChainPresent(c, s, dst, w, r, f);
}
HRESULT STDMETHODCALLTYPE hkReset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* p) {
    Count(kReset);
    if (p) LogParams("Reset", *p);
    xr::ReleaseDevice();
    HRESULT hr;
    if (p) {
        D3DPRESENT_PARAMETERS copy = ForceInterval(*p);
        hr = oReset(d, &copy);
        copy.PresentationInterval = p->PresentationInterval;
        *p = copy;
    } else {
        hr = oReset(d, p);
    }
    Log("Reset -> 0x%08lx", hr);
    return hr;
}
HRESULT STDMETHODCALLTYPE hkSetTransform(IDirect3DDevice9* d, D3DTRANSFORMSTATETYPE t,
                                         const D3DMATRIX* m) {
    if (t == D3DTS_VIEW) Count(kSetView);
    else if (t == D3DTS_PROJECTION) Count(kSetProj);
    else if (t == D3DTS_WORLD) Count(kSetWorld);
    if (m) SampleTransform(t, *m);
    m = hud::OnSetTransform(d, t, m);
    probe::Transform(t, m);
    return oSetTransform(d, t, m);
}
HRESULT STDMETHODCALLTYPE hkSetVsConst(IDirect3DDevice9* d, UINT reg, const float* v, UINT n) {
    Count(kSetVsConst);
    probe::VsConstants(reg, v, n);
    return oSetVsConst(d, reg, v, n);
}

void STDMETHODCALLTYPE hkSetGammaRamp(IDirect3DDevice9* d, UINT chain, DWORD flags,
                                      const D3DGAMMARAMP* r) {
    static D3DGAMMARAMP last;
    static int logged = 0;
    // so quando muda: a rampa de tela cheia nao entra na copia; precisamos saber se o brilho a usa (#21)
    if (r && logged < 200 && (!logged || memcmp(&last, r, sizeof(last)) != 0)) {
        last = *r;
        ++logged;
        Log("SetGammaRamp: flags=0x%lx vermelho[64]=%u [128]=%u [192]=%u [255]=%u verde[128]=%u azul[128]=%u",
            flags, r->red[64], r->red[128], r->red[192], r->red[255], r->green[128], r->blue[128]);
    }
    oSetGammaRamp(d, chain, flags, r);
}

void* Slot(void* com, int index) { return (*static_cast<void***>(com))[index]; }

void HookDevice(IDirect3DDevice9* dev) {
    static bool done = false;
    if (done) return;
    done = true;
    Hook("Device::Reset", Slot(dev, 16), hkReset, reinterpret_cast<void**>(&oReset));
    Hook("Device::Present", Slot(dev, 17), hkPresent, reinterpret_cast<void**>(&oPresent));
    Hook("Device::SetGammaRamp", Slot(dev, 21), hkSetGammaRamp,
         reinterpret_cast<void**>(&oSetGammaRamp));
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
    probe::HookDevice(dev);
}

HRESULT STDMETHODCALLTYPE hkCreateDevice(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND focus,
                                         DWORD behavior, D3DPRESENT_PARAMETERS* p,
                                         IDirect3DDevice9** out) {
    Log("CreateDevice: adapter=%u tipo=%d foco=%p behavior=0x%lx", adapter, type, focus, behavior);
    if (p) LogParams("CreateDevice", *p);
    xr::ReleaseDevice();
    HRESULT hr;
    if (p) {
        D3DPRESENT_PARAMETERS copy = ForceInterval(*p);
        hr = oCreateDevice(d3d, adapter, type, focus, behavior, &copy, out);
        copy.PresentationInterval = p->PresentationInterval;
        *p = copy;
    } else {
        hr = oCreateDevice(d3d, adapter, type, focus, behavior, p, out);
    }
    Log("CreateDevice -> 0x%08lx device=%p", hr, out ? *out : nullptr);
    if (SUCCEEDED(hr) && out && *out) HookDevice(*out);
    return hr;
}

IDirect3D9* WINAPI hkCreateD3D9(UINT sdk) {
    // Guarda: se o 9On12 chamar Direct3DCreate9 por dentro, vai direto ao original.
    static thread_local bool inside = false;
    if (inside) return oCreateD3D9(sdk);
    inside = true;
    IDirect3D9* d3d = xr::Create9(sdk);
    if (!d3d) d3d = oCreateD3D9(sdk);
    inside = false;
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

bool Hook(const char* name, void* target, void* detour, void** original) {
    MH_STATUS s = MH_CreateHook(target, detour, original);
    if (s == MH_OK) s = MH_EnableHook(target);
    Log("hook %s em %p: %s", name, target, MH_StatusToString(s));
    return s == MH_OK;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(self);
    InitializeCriticalSection(&g_logLock);
    InitializeCriticalSection(&g_sampleLock);
    QueryPerformanceFrequency(&g_qpcFreq);
    OpenLog(self);
    Log("shvr: plugin carregado (#38 estereo)");
    xr::Load(self);
    head::Load(self);
    probe::Load(self);
    controls::Load(self);
    body::Load(self);
    hud::Load(self, &oSetTransform);
    LoadVideoIni(self, &g_fpsLimit);
    Log("video: FpsLimit=%d", g_fpsLimit);
    MH_STATUS s = MH_Initialize();
    if (s != MH_OK) {
        Log("MH_Initialize: %s", MH_StatusToString(s));
        return TRUE;
    }
    HookGame();
    inputprobe::Install(self);
    if (void* exitProcess = reinterpret_cast<void*>(
            GetProcAddress(GetModuleHandleA("kernel32.dll"), "ExitProcess")))
        Hook("ExitProcess", exitProcess, hkExitProcess, reinterpret_cast<void**>(&oExitProcess));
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
    HANDLE m = CreateThread(nullptr, 0, MarkThread, nullptr, 0, nullptr);
    if (m) CloseHandle(m);
    return TRUE;
}
