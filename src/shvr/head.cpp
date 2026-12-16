// Vista pela cabeca (#38). Enderecos valem so para o game.exe conferido em shvr.cpp.
#include "head.h"
#include "log.h"

#include <atomic>
#include <cmath>
#include <cstring>

namespace head {
namespace {

const DWORD kPerFrameCamSet = 0x004F3A1F;  // retorno do CamSet do update por quadro
const int kModeGame = 1, kSourceController = 4;
const ULONGLONG kEnterMs = 150;  // gameplay estavel por este tempo antes de a vista seguir a cabeca

bool g_enabled = true;
float g_testYaw = 0;  // radianos; diferente de 0 = cabeca falsa, sem headset

// quadro em montagem
const BYTE* g_cam = nullptr;  // camera do primeiro CamSet por quadro
bool g_apply = false, g_world = false;
bool g_broken = false;  // projecao ilegivel: a camera deixa de seguir a cabeca
xr::FrameTag g_tag;
headmath::Pose g_rel;
ULONGLONG g_eligibleSince = 0;
const char* g_reason = "inicio";

// ultima troca feita: quando o jogo "mantem o anterior" (fontes 0 e 1) devolvemos o original
float g_orig[12], g_out[12];
bool g_haveOut = false;

std::atomic<float> g_gameYawDeg{0}, g_headYawDeg{0};
std::atomic<long> g_applied{0};

// Por que a camera nao segue a cabeca neste quadro (nullptr = segue).
const char* Blocked(const BYTE* cam) {
    __try {
        const int mode = *reinterpret_cast<const int*>(0x007DA1B8);
        const DWORD flags = *reinterpret_cast<const DWORD*>(0x007DA1AC);
        const int camSource = *reinterpret_cast<const int*>(cam + 0x3CC);
        if (mode != kModeGame) return "modo";
        if (flags & 0x10) return "blender";
        const int source =
            camSource == 10 ? reinterpret_cast<const int*>(0x0065BF5C)[mode] : camSource;
        if (source != kSourceController) return "fonte";
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return "memoria";
    }
    return nullptr;
}

void Decide(const BYTE* cam) {
    g_apply = false;
    const char* why = !g_enabled ? "desligada no ini" : g_broken ? "projecao estranha" : Blocked(cam);
    if (!why) {
        if (g_testYaw != 0) {
            g_rel = headmath::Pose{};
            headmath::YawQuat(g_testYaw, g_rel.q);
            g_tag.pose = g_rel;
        } else {
            xr::Head h;
            if (xr::GetHead(&h)) {
                g_rel = h.rel;
                g_tag.pose = h.local;
            } else {
                why = "sem pose do headset";
            }
        }
    }
    const ULONGLONG now = GetTickCount64();
    if (why) {
        g_eligibleSince = 0;
    } else {
        if (!g_eligibleSince) g_eligibleSince = now;
        if (now - g_eligibleSince < kEnterMs) why = "esperando estabilizar";
    }
    g_apply = !why;
    g_reason = why;
}

}  // namespace

void Load(HMODULE self) {
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(self, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    char* dot = strrchr(path, '.');
    if (!dot || dot + 5 > path + MAX_PATH) return;
    strcpy_s(dot, path + MAX_PATH - dot, ".ini");
    g_enabled = GetPrivateProfileIntA("Head", "View", 1, path) != 0;
    // GetPrivateProfileInt nao aceita negativo de forma documentada: le como texto
    char text[16];
    GetPrivateProfileStringA("Head", "TestYawDeg", "0", text, sizeof(text), path);
    const int deg = atoi(text);
    g_testYaw = deg * 0.01745329252f;
    Log("cabeca: View=%d TestYawDeg=%d", g_enabled, deg);
}

const float* CamSet(const BYTE* cam, const float* xf, DWORD ret) {
    if (ret != kPerFrameCamSet) return xf;
    // O mesmo retorno serve a outras cameras (screenshot): so a primeira do quadro decide.
    if (!g_cam) {
        g_cam = cam;
        Decide(cam);
    }
    if (cam != g_cam) return xf;
    __try {
        float game[12];
        const bool kept = g_haveOut && !memcmp(xf, g_out, sizeof(g_out));
        memcpy(game, kept ? g_orig : xf, sizeof(game));
        if (!g_apply) {
            if (!kept) return xf;
            g_haveOut = false;
            memcpy(g_out, game, sizeof(game));
            return g_out;
        }
        memcpy(g_orig, game, sizeof(game));
        headmath::Compose(game, g_rel, g_out);
        g_haveOut = true;
        g_gameYawDeg = headmath::YawOfRight(game) * 57.29578f;
        g_headYawDeg = headmath::YawOfQuat(g_rel.q) * 57.29578f;
        return g_out;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_apply = false;
        g_reason = "memoria";
        return xf;
    }
}

void RenderWorld() { g_world = true; }

// O tipo da camada segue o que foi desenhado: se a camera recebeu a cabeca e o mundo foi desenhado,
// a imagem e da cabeca.
xr::FrameTag EndFrame() {
    xr::FrameTag tag = g_tag;
    if (!g_cam) {  // tela 2D, carregamento, menu
        g_eligibleSince = 0;
        g_reason = "sem CamSet";
    } else if (g_apply && !g_world) {
        g_reason = "sem mundo no quadro";
    } else if (g_apply) {
        __try {
            // o FOV enviado ao headset e o da projecao que o jogo montou neste CamSet
            const float* proj = reinterpret_cast<const float*>(g_cam + 0x19C);
            const float x = proj[0], y = proj[5];
            if (x > 0.1f && x < 10 && y > 0.1f && y < 10) {
                tag.tanH = 1 / x;
                tag.tanV = 1 / y;
                tag.head = true;
            } else {
                g_broken = true;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_broken = true;
        }
        if (g_broken) g_reason = "projecao estranha";
    }
    static bool last = false;
    static ULONGLONG window = 0;
    static int lines = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - window >= 1000) {
        window = now;
        lines = 0;
    }
    if (tag.head != last && lines < 10) {
        ++lines;
        last = tag.head;
        if (tag.head)
            Log("vista: cabeca (fov %.1f x %.1f graus)", 2 * atanf(tag.tanH) * 57.29578f,
                2 * atanf(tag.tanV) * 57.29578f);
        else
            Log("vista: painel (%s)", g_reason ? g_reason : "?");
    }
    if (tag.head) ++g_applied;
    g_cam = nullptr;
    g_apply = g_world = false;
    g_tag = xr::FrameTag{};
    return tag;
}

void LogSecond() {
    const long n = g_applied.exchange(0);
    // yawjogo com o mouse parado tem de ficar parado: se andar sozinho, a vista esta realimentando
    if (n)
        Log("cabeca: quadros=%ld yawjogo=%.2f yawcabeca=%.2f", n, g_gameYawDeg.load(),
            g_headYawDeg.load());
}

}  // namespace head
