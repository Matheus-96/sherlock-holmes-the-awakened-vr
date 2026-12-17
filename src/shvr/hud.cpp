#include "hud.h"
#include "head.h"
#include "headmath.h"
#include "log.h"

#include <atomic>
#include <cmath>
#include <cstring>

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
    Log("hud: Overlay=%d DistCm=%d WidthDeg=%d", g_on, static_cast<int>(g_dist * 100 + 0.5f), g_widthDeg);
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

void BeginOverlay() {
    g_active = false;
    WatchIni();
    if (!g_on || !g_set || !*g_set) return;
    float tan[4], off[3];
    if (!head::DrawingEye(tan, off)) return;
    if (!g_dev || !g_haveProj) {
        ++g_skipped;
        return;
    }
    headmath::HudPlane(tan, off, g_dist, g_halfX, g_halfY, g_s, g_c);
    Adjust(g_proj);
    (*g_set)(g_dev, D3DTS_PROJECTION, &g_adjusted);
    g_active = true;
    ++g_overlays;
}

void EndOverlay() {
    if (!g_active) return;
    g_active = false;
    (*g_set)(g_dev, D3DTS_PROJECTION, &g_proj);  // o que o jogo acredita estar no device
}

bool Active() { return g_active; }

void LogSecond() {
    const long n = g_overlays.exchange(0), skipped = g_skipped.exchange(0);
    if (n || skipped) Log("hud: camada por olho=%ld sem-projecao=%ld (s %.3f %.3f c %.3f %.3f)", n, skipped,
                          g_s[0], g_s[1], g_c[0], g_c[1]);
}

}  // namespace hud
