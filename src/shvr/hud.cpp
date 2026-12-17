#include "hud.h"
#include "controls.h"
#include "head.h"
#include "headmath.h"
#include "log.h"
#include "xr.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <string>

namespace hud {
namespace {

const SetTransformFn* g_set = nullptr;
bool g_on = true;           // [Hud] Overlay
float g_dist = 1.5f;        // [Hud] DistCm, em metros
float g_halfX = 0.577f;     // meia largura do plano em tangente, de [Hud] WidthDeg
float g_halfY = 0.433f;     // a tela virtual do jogo e 1024x768 (4:3)

char g_ini[MAX_PATH] = "";
FILETIME g_iniTime{};
int g_widthDeg = 60;
bool g_actionOnItem = true;  // [Hud] ActionOnItem
float g_actionScale = 1.5f;  // [Hud] ActionScale

// Elementos 2D (stillframe): nome em +1, visivel em +0x44A, x/y em +0x410/+0x414, largura e altura em
// +0x420/+0x428 (docs/08-telas-hud.md).
const int kVisible = 0x44A, kX = 0x410, kY = 0x414, kW = 0x420, kH = 0x428;
std::wstring g_subText;                  // ultimo texto posto em quest_dialog_textimage
BYTE* g_hidden[2] = {};                  // legenda original escondida neste grupo (texto e fundo)
BYTE g_hiddenWas[2] = {};                // valor de +0x44A antes de esconder
BYTE* g_moved = nullptr;                 // icone de acao deslocado neste grupo
float g_movedSaved[4];                   // x, y, largura e altura originais
std::atomic<long> g_actionMoves{0}, g_subHides{0}, g_actionOff{0}, g_actionHidden{0}, g_fullSkips{0};
BYTE g_movedVisible = 0;  // +0x44A do icone, quando o mod o esconde

IDirect3DDevice9* g_dev = nullptr;
D3DMATRIX g_proj;           // ultima projecao que o jogo passou (a dele, sem ajuste)
bool g_haveProj = false;
bool g_active = false;      // dentro do grupo 0 numa passada por olho
float g_s[2], g_c[2];       // ndc_olho = s * ndc + c, do olho em desenho
D3DMATRIX g_adjusted;

std::atomic<long> g_overlays{0}, g_skipped{0};

// Projecao do jogo seguida do ajuste do olho (vetor-linha: v * P * M).
void Adjust(const D3DMATRIX& p) {
    g_adjusted = p;
    for (int r = 0; r < 4; ++r) {
        float* row = &g_adjusted.m[r][0];
        const float w = p.m[r][3];
        row[0] = p.m[r][0] * g_s[0] + w * g_c[0];
        row[1] = p.m[r][1] * g_s[1] + w * g_c[1];
    }
}

void ReadIni() {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (GetFileAttributesExA(g_ini, GetFileExInfoStandard, &a)) g_iniTime = a.ftLastWriteTime;
    g_on = GetPrivateProfileIntA("Hud", "Overlay", 1, g_ini) != 0;
    const int distCm = GetPrivateProfileIntA("Hud", "DistCm", 150, g_ini);
    const int widthDeg = GetPrivateProfileIntA("Hud", "WidthDeg", 60, g_ini);
    if (distCm >= 30 && distCm <= 1000) g_dist = distCm / 100.0f;
    if (widthDeg >= 10 && widthDeg <= 150) {
        g_widthDeg = widthDeg;
        g_halfX = std::tan(widthDeg * 0.5f * 0.01745329252f);
        g_halfY = g_halfX * 768.0f / 1024.0f;
    }
    g_actionOnItem = GetPrivateProfileIntA("Hud", "ActionOnItem", 1, g_ini) != 0;
    const int scalePct = GetPrivateProfileIntA("Hud", "ActionScalePct", 150, g_ini);
    if (scalePct >= 50 && scalePct <= 400) g_actionScale = scalePct / 100.0f;
    Log("hud: Overlay=%d DistCm=%d WidthDeg=%d ActionOnItem=%d ActionScalePct=%d", g_on,
        static_cast<int>(g_dist * 100 + 0.5f), g_widthDeg, g_actionOnItem, static_cast<int>(g_actionScale * 100 + 0.5f));
}

// As tres chaves valem com o jogo aberto: rele quando o shvr.ini muda (no maximo uma vez por segundo).
void WatchIni() {
    static ULONGLONG checked = 0;
    const ULONGLONG now = GetTickCount64();
    if (!g_ini[0] || now - checked < 1000) return;
    checked = now;
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (GetFileAttributesExA(g_ini, GetFileExInfoStandard, &a) &&
        CompareFileTime(&a.ftLastWriteTime, &g_iniTime) != 0)
        ReadIni();
}

}  // namespace

void Load(HMODULE self, const SetTransformFn* original) {
    g_set = original;
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(self, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    char* dot = strrchr(path, '.');
    if (!dot) return;
    strcpy_s(dot, path + MAX_PATH - dot, ".ini");
    strcpy_s(g_ini, path);
    ReadIni();
}

const D3DMATRIX* OnSetTransform(IDirect3DDevice9* dev, D3DTRANSFORMSTATETYPE t, const D3DMATRIX* m) {
    if (t != D3DTS_PROJECTION || !m) return m;
    g_dev = dev;
    g_proj = *m;
    g_haveProj = true;
    if (!g_active) return m;
    Adjust(g_proj);
    return &g_adjusted;
}

namespace {

bool NameIs(const BYTE* e, const char* name) {
    __try {
        return strcmp(reinterpret_cast<const char*>(e + 1), name) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

float& F(BYTE* e, int off) { return *reinterpret_cast<float*>(e + off); }

// Os tres elementos que o mod trata, achados pelo nome na lista do grupo (ctx +0x38, contagem +0x40).
// full: primeiro elemento visivel que cobre quase a tela toda (escurecimento, flash): com ele o plano
// fica desligado, para cobrir a vista inteira como no jogo (senao vira um retangulo).
void FindElements(const BYTE* ctx, BYTE** text, BYTE** bg, BYTE** action, BYTE** full) {
    *text = *bg = *action = *full = nullptr;
    __try {
        const int count = *reinterpret_cast<const int*>(ctx + 0x40);
        BYTE* const* list = *reinterpret_cast<BYTE* const* const*>(ctx + 0x38);
        for (int i = 0; i < count && i < 4096; ++i) {
            BYTE* e = list[i];
            if (!e) continue;
            // a lista tem os dois grupos: so o 0 (bit 5 de +0x11C), como em 0x4D4A30
            if ((*reinterpret_cast<const DWORD*>(e + 0x11C) >> 5) & 1) continue;
            if (!*text && NameIs(e, "quest_dialog_textimage")) *text = e;
            else if (!*bg && NameIs(e, "quest_dialog_bg")) *bg = e;
            else if (!*action && NameIs(e, "quest_action")) *action = e;
            if (!*full && e[kVisible] && F(e, kW) >= 900 && F(e, kH) >= 650 && F(e, kX) <= 62 && F(e, kY) <= 59)
                *full = e;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *text = *bg = *action = *full = nullptr;
    }
}

// Icone de acao em cada olho sobre o item: o ponto do item vai a tangentes do olho, ao NDC do olho e,
// desfazendo o plano (ndc_olho = s * ndc + c), a tela virtual 1024x768. A disparidade sai a do item.
void MoveAction(BYTE* action) {
    float point[3], t[2], tan[4], off[3];
    if (!g_actionOnItem || !g_active || !head::DrawingEye(tan, off)) return;
    __try {
        if (!action[kVisible]) return;
        g_movedSaved[0] = F(action, kX);
        g_movedSaved[1] = F(action, kY);
        g_movedSaved[2] = F(action, kW);
        g_movedSaved[3] = F(action, kH);
        g_movedVisible = action[kVisible];
        g_moved = action;
        // sem item da mao (o jogo atrasado em relacao a escolha): esconde, em vez de piscar no centro
        if (!controls::ActionPoint(point) || !head::EyeTangents(point, t)) {
            action[kVisible] = 0;
            ++g_actionHidden;
            return;
        }
        const float ex = (2 * t[0] - (tan[1] + tan[0])) / (tan[1] - tan[0]);
        const float ey = (2 * t[1] - (tan[2] + tan[3])) / (tan[2] - tan[3]);
        const float gx = (ex - g_c[0]) / g_s[0], gy = (ey - g_c[1]) / g_s[1];
        const float vx = (gx + 1) * 512, vy = (1 - gy) * 384;
        // 0x4D1130 descarta o elemento fora de 0..1024 x 0..768 (o plano de WidthDeg)
        if (vx < 0 || vx > 1024 || vy < 0 || vy > 768) ++g_actionOff;
        const float w = g_movedSaved[2] * g_actionScale, h = g_movedSaved[3] * g_actionScale;
        F(action, kW) = w;
        F(action, kH) = h;
        F(action, kX) = vx - w / 2;
        F(action, kY) = vy - h / 2;
        ++g_actionMoves;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_moved = nullptr;
    }
}

}  // namespace

void BeginOverlay(const BYTE* ctx) {
    g_active = false;
    g_hidden[0] = g_hidden[1] = nullptr;
    g_moved = nullptr;
    WatchIni();
    BYTE *text = nullptr, *bg = nullptr, *action = nullptr, *full = nullptr;
    if (ctx) FindElements(ctx, &text, &bg, &action, &full);
    // legenda: a camada propria mostra o texto enquanto o elemento original estiver visivel
    bool subVisible = false;
    __try {
        subVisible = text && text[kVisible] && !g_subText.empty();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    xr::SetSubtitle(subVisible ? g_subText.c_str() : nullptr);

    // sobre a vista pela cabeca a legenda original some: fica a camada propria (com ou sem o plano)
    if (subVisible && xr::SubtitleOk() && head::DrawingHeadView()) {
        __try {
            BYTE* const els[2] = {text, bg};
            for (int i = 0; i < 2; ++i)
                if (els[i] && els[i][kVisible]) {
                    g_hiddenWas[i] = els[i][kVisible];
                    (g_hidden[i] = els[i])[kVisible] = 0;
                }
            ++g_subHides;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    float tan[4], off[3];
    if (!g_on || !g_set || !*g_set) return;
    if (!head::DrawingEye(tan, off)) return;
    if (full) {
        ++g_fullSkips;
        static const BYTE* logged = nullptr;
        if (full != logged) {
            logged = full;
            __try {
                Log("hud: tela cheia \"%.40s\" (%.0f %.0f %.0fx%.0f): plano desligado enquanto visivel",
                    reinterpret_cast<const char*>(full + 1), F(full, kX), F(full, kY), F(full, kW), F(full, kH));
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
        return;
    }
    if (!g_dev || !g_haveProj) {
        ++g_skipped;
        return;
    }
    headmath::HudPlane(tan, off, g_dist, g_halfX, g_halfY, g_s, g_c);
    Adjust(g_proj);
    (*g_set)(g_dev, D3DTS_PROJECTION, &g_adjusted);
    g_active = true;
    ++g_overlays;
    if (action) MoveAction(action);
}

void EndOverlay() {
    __try {
        for (int i = 0; i < 2; ++i)
            if (g_hidden[i]) {
                g_hidden[i][kVisible] = g_hiddenWas[i];
                g_hidden[i] = nullptr;
            }
        if (g_moved) {
            g_moved[kVisible] = g_movedVisible;
            F(g_moved, kX) = g_movedSaved[0];
            F(g_moved, kY) = g_movedSaved[1];
            F(g_moved, kW) = g_movedSaved[2];
            F(g_moved, kH) = g_movedSaved[3];
            g_moved = nullptr;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    if (!g_active) return;
    g_active = false;
    (*g_set)(g_dev, D3DTS_PROJECTION, &g_proj);  // o que o jogo acredita estar no device
}

// copia o texto largo da variavel do jogo (tipo 3) para "out"; 0 = sem texto
int CopyWide(const BYTE* var, wchar_t* out, int cap) {
    int n = 0;
    __try {
        if (*reinterpret_cast<const int*>(var + 0x48) == 3) {
            const wchar_t* w = *reinterpret_cast<const wchar_t* const*>(var + 0x40);
            for (; w && w[n] && n < cap - 1; ++n) out[n] = w[n];
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        n = 0;
    }
    out[n] = 0;
    return n;
}

void OnSetText(const BYTE* elem, const BYTE* var) {
    if (!NameIs(elem, "quest_dialog_textimage")) return;
    static wchar_t buf[2048];
    CopyWide(var, buf, 2048);
    g_subText = buf;
}

bool Active() { return g_active; }

void LogSecond() {
    const long n = g_overlays.exchange(0), skipped = g_skipped.exchange(0);
    const long moves = g_actionMoves.exchange(0), hides = g_subHides.exchange(0);
    const long off = g_actionOff.exchange(0), hidden = g_actionHidden.exchange(0), full = g_fullSkips.exchange(0);
    if (n || skipped || hides || full)
        Log("hud: camada por olho=%ld sem-projecao=%ld tela-cheia=%ld icone-no-item=%ld icone-fora=%ld "
            "icone-sem-item=%ld legenda-escondida=%ld (s %.3f %.3f c %.3f %.3f)",
            n, skipped, full, moves, off, hidden, hides, g_s[0], g_s[1], g_c[0], g_c[1]);
}

}  // namespace hud
