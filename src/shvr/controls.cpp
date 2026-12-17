// Controles Touch e interacao pela mao (#39). Enderecos valem so para o game.exe conferido em shvr.cpp
// (docs/06-controles.md).
#include "controls.h"
#include "head.h"
#include "headmath.h"
#include "log.h"
#include "xr.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace controls {
namespace {

// ---------------------------------------------------------------- ini
char g_iniPath[MAX_PATH] = "";
bool g_left = false;           // [Controls] Hand=L: mao principal esquerda
bool g_snap = false;           // [Controls] Turn=snap
float g_turnSpeedDeg = 120;    // giro suave, graus/s com o analogico no fim
float g_snapDeg = 30;
float g_countsPerDeg = 10;     // contagens de mouse por grau para a direita; medido no log "giro:"
bool g_autoCalibrate = true;
float g_cursorSpeed = 800;     // cursor nos menus, contagens/s com o analogico no fim
bool g_injectWithoutFocus = true;
bool g_pointer = true;         // [Controls] Pointer (#40): o raio do controle no painel move o cursor
bool g_interact = true;        // [Hands] Interact
float g_slack = 0.25f;         // [Hands] ReachSlackCm
float g_sticky = 0.08f;        // [Hands] StickyCm (#40)
int g_point = 0;               // [Hands] Point: 0 = zona+0x174, 1 = zona+0x188
float g_testHand = 0, g_testHandDown = 0;  // [Hands] TestHandCm / TestHandDownCm (sem headset)
bool g_handLog = true;         // [Debug] HandLog

int IniInt(const char* sec, const char* key, int def) { return GetPrivateProfileIntA(sec, key, def, g_iniPath); }
// GetPrivateProfileInt nao aceita negativo de forma documentada: le como texto
float IniFloat(const char* sec, const char* key, float def) {
    char t[32], d[32];
    snprintf(d, sizeof(d), "%g", def);
    GetPrivateProfileStringA(sec, key, d, t, sizeof(t), g_iniPath);
    return static_cast<float>(atof(t));
}

// ---------------------------------------------------------------- acoes do jogo
struct Input {
    int dev = 0;    // 0 nenhum, 1 teclado (ofs = DIK), 2 mouse (ofs = DIMOFS)
    DWORD ofs = 0;
    char name[24] = "";
};

// Nome de tecla do setup.ini -> entrada DirectInput, pelas tabelas do proprio jogo (entrada de 0x28
// bytes: DIK/DIMOFS em +4, ponteiro do nome em +0xC).
Input ByKeyName(const char* key) {
    Input in;
    const struct { DWORD base; int count; int dev; } tables[] = {{0x006BC740, 8, 2}, {0x006BCDF8, 102, 1}};
    __try {
        for (const auto& t : tables)
            for (int i = 0; i < t.count; ++i) {
                const BYTE* e = reinterpret_cast<const BYTE*>(t.base + i * 0x28);
                const char* name = *reinterpret_cast<const char* const*>(e + 0xC);
                if (name && !_stricmp(name, key)) {
                    in.dev = t.dev;
                    in.ofs = *reinterpret_cast<const DWORD*>(e + 4);
                    strncpy_s(in.name, key, _TRUNCATE);
                    return in;
                }
            }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return in;
}

char g_setupPath[MAX_PATH] = "";

// Acao do jogo ("special0") -> primeiro vinculo de teclado ou mouse em [keys] (JOYn nao serve).
Input ByAction(const char* action) {
    for (int i = 0; i < 2; ++i) {
        char key[48], val[32];
        snprintf(key, sizeof(key), "%s_%d", action, i);
        GetPrivateProfileStringA("keys", key, "", val, sizeof(val), g_setupPath);
        if (!val[0] || !_strnicmp(val, "JOY", 3)) continue;
        Input in = ByKeyName(val);
        if (in.dev) return in;
        Log("controles: tecla \"%s\" de %s nao esta nas tabelas do jogo", val, key);
    }
    return Input{};
}

// ---------------------------------------------------------------- papeis dos botoes
enum Role {
    kPrimaryGrip, kPrimaryTrigger, kPrimaryLower, kPrimaryUpper, kOffGrip, kOffTrigger, kOffLower,
    kOffUpper, kMenuRole, kMoveStickClick, kTurnStickClick, kRoles
};
const char* const kRoleNames[kRoles] = {"PrimaryGrip", "PrimaryTrigger", "PrimaryLower", "PrimaryUpper",
                                        "OffGrip",     "OffTrigger",     "OffLower",     "OffUpper",
                                        "Menu",        "MoveStickClick", "TurnStickClick"};
const char* const kRoleDefaults[kRoles] = {"special0", "menu:special0", "gamemenuinventory", "special1", "",
                                           "", "hint", "gamemenudocuments", "mainmenu", "switchmove", ""};
struct Binding {
    Input game, menu;  // destino no gameplay em 1a pessoa e fora dele
};
Binding g_bind[kRoles];
Input g_walk[4];  // forward, back, left, right
bool g_ready = false;

xr::Button Physical(Role r) {
    const bool L = g_left;
    switch (r) {
        case kPrimaryGrip: return L ? xr::kGripL : xr::kGripR;
        case kPrimaryTrigger: return L ? xr::kTriggerL : xr::kTriggerR;
        case kPrimaryLower: return L ? xr::kX : xr::kA;
        case kPrimaryUpper: return L ? xr::kY : xr::kB;
        case kOffGrip: return L ? xr::kGripR : xr::kGripL;
        case kOffTrigger: return L ? xr::kTriggerR : xr::kTriggerL;
        case kOffLower: return L ? xr::kA : xr::kX;
        case kOffUpper: return L ? xr::kB : xr::kY;
        case kMenuRole: return xr::kMenu;  // so existe na mao esquerda
        case kMoveStickClick: return L ? xr::kStickR : xr::kStickL;
        default: return L ? xr::kStickL : xr::kStickR;
    }
}
int PrimaryHand() { return g_left ? 0 : 1; }

// "special0" = os dois modos; "menu:x" / "game:y" = so um; varios separados por espaco
void ParseBinding(Role r, const char* text) {
    char buf[128];
    strncpy_s(buf, text, _TRUNCATE);
    char* ctx = nullptr;
    for (char* tok = strtok_s(buf, " ,;", &ctx); tok; tok = strtok_s(nullptr, " ,;", &ctx)) {
        bool game = true, menu = true;
        if (!_strnicmp(tok, "menu:", 5)) game = false, tok += 5;
        else if (!_strnicmp(tok, "game:", 5)) menu = false, tok += 5;
        Input in = ByAction(tok);
        if (!in.dev) {
            Log("controles: acao \"%s\" (%s) sem tecla ou botao de mouse em [keys]", tok, kRoleNames[r]);
            continue;
        }
        if (game) g_bind[r].game = in;
        if (menu) g_bind[r].menu = in;
        Log("controles: %s -> %s = %s (%s ofs 0x%lX)%s", kRoleNames[r], tok, in.name,
            in.dev == 1 ? "teclado" : "mouse", in.ofs, game && menu ? "" : game ? " so no jogo" : " so fora do jogo");
    }
}

// ---------------------------------------------------------------- fila de eventos por device
struct Ev { DWORD ofs, data; };
struct Queue {
    Ev ev[128];
    int n = 0;
    void Push(DWORD ofs, DWORD data) {
        if (n < 128) ev[n++] = {ofs, data};
    }
} g_q[3];  // [1] teclado, [2] mouse

void Emit(const Input& in, bool down) {
    if (in.dev) g_q[in.dev].Push(in.ofs, down ? 0x80 : 0);
}

// mouse relativo: o leitor descarta |v| > 1000 (FUN_004136A0); fatias de no maximo 900
float g_dxAcc = 0, g_dyAcc = 0;
void PushMouse(DWORD ofs, float* acc) {
    long v = static_cast<long>(*acc);
    *acc -= v;
    while (v) {
        const long part = v > 900 ? 900 : v < -900 ? -900 : v;
        g_q[2].Push(ofs, static_cast<DWORD>(part));
        v -= part;
    }
}

// ---------------------------------------------------------------- estado por quadro
bool g_rawGame = false, g_game = false;  // gameplay em 1a pessoa (bruto e com 0,15 s de estabilidade)
ULONGLONG g_rawSince = 0;
unsigned g_seenPresses[xr::kButtons] = {};
bool g_seenDown[xr::kButtons] = {};
Input g_locked[kRoles];       // destino travado do aperto ate soltar
ULONGLONG g_menuDownAt = 0;
bool g_walkDown[4] = {};
bool g_snapArmed = true;
ULONGLONG g_lastUpdate = 0;
LARGE_INTEGER g_lastQpc{};

// contadores do segundo (log "controles:")
long g_secPress = 0, g_secDx = 0;

void UpdateMode() {
    float xf[12];
    const bool raw = head::GameView(xf);
    const ULONGLONG now = GetTickCount64();
    if (raw != g_rawGame) {
        g_rawGame = raw;
        g_rawSince = now;
    }
    if (g_game != g_rawGame && now - g_rawSince >= 150) {
        g_game = g_rawGame;
        Log("controles: modo %s", g_game ? "gameplay (andar e girar)" : "menu (cursor)");
    }
}

void ReleaseWalk() {
    for (int i = 0; i < 4; ++i)
        if (g_walkDown[i]) {
            Emit(g_walk[i], false);
            g_walkDown[i] = false;
        }
}

void Update(const xr::Controls& c) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    float dt = g_lastQpc.QuadPart ? static_cast<float>(now.QuadPart - g_lastQpc.QuadPart) / freq.QuadPart : 0;
    if (dt > 0.1f) dt = 0.1f;
    g_lastQpc = now;
    UpdateMode();

    // botoes: destino escolhido no aperto, mantido ate soltar
    for (int r = 0; r < kRoles; ++r) {
        const xr::Button b = Physical(static_cast<Role>(r));
        const bool down = c.down[b];
        const unsigned presses = c.presses[b] - g_seenPresses[b];
        g_seenPresses[b] = c.presses[b];
        const bool wasDown = g_seenDown[b];
        g_seenDown[b] = down;
        const Input& dest = g_game ? g_bind[r].game : g_bind[r].menu;
        if (r == kMenuRole) {
            // Menu: toque curto = acao ao soltar; segurar 1 s recentra (thread XR)
            if (presses || (down && !wasDown)) g_menuDownAt = GetTickCount64();
            if (!down && g_menuDownAt && GetTickCount64() - g_menuDownAt < 600) {
                Emit(dest, true);
                Emit(dest, false);
                ++g_secPress;
            }
            if (!down) g_menuDownAt = 0;
            continue;
        }
        if (presses && !g_locked[r].dev && dest.dev) {
            g_locked[r] = dest;
            Emit(dest, true);
            ++g_secPress;
        } else if (presses > 1 && g_locked[r].dev) {  // soltou e apertou de novo entre duas leituras
            Emit(g_locked[r], false);
            Emit(g_locked[r], true);
        }
        if (!down && g_locked[r].dev) {
            Emit(g_locked[r], false);
            g_locked[r] = Input{};
        }
    }

    const int hp = PrimaryHand(), ho = 1 - hp;
    // andar: analogico da mao de apoio, so no gameplay
    if (g_game) {
        const float x = c.stick[ho][0], y = c.stick[ho][1];
        const bool want[4] = {g_walkDown[0] ? y > 0.35f : y > 0.5f, g_walkDown[1] ? y < -0.35f : y < -0.5f,
                              g_walkDown[2] ? x < -0.35f : x < -0.5f, g_walkDown[3] ? x > 0.35f : x > 0.5f};
        for (int i = 0; i < 4; ++i)
            if (want[i] != g_walkDown[i]) {
                Emit(g_walk[i], want[i]);
                g_walkDown[i] = want[i];
            }
    } else {
        ReleaseWalk();
    }

    // analogico da mao principal: giro no gameplay (so X), cursor nos menus
    const float x = c.stick[hp][0], y = c.stick[hp][1];
    if (g_game) {
        if (g_snap) {
            if (g_snapArmed && std::fabs(x) > 0.7f) {
                g_snapArmed = false;
                g_dxAcc += (x > 0 ? 1 : -1) * g_snapDeg * g_countsPerDeg;
            } else if (std::fabs(x) < 0.3f) {
                g_snapArmed = true;
            }
        } else if (std::fabs(x) > 0.15f) {
            const float k = (std::fabs(x) - 0.15f) / 0.85f;
            g_dxAcc += (x > 0 ? 1 : -1) * k * k * g_turnSpeedDeg * g_countsPerDeg * dt;
        }
        g_dyAcc = 0;  // a vista so inclina com a cabeca
    } else {
        if (std::fabs(x) > 0.15f) g_dxAcc += x * g_cursorSpeed * dt;
        if (std::fabs(y) > 0.15f) g_dyAcc -= y * g_cursorSpeed * dt;
    }
    PushMouse(0, &g_dxAcc);
    PushMouse(4, &g_dyAcc);
}

// ---------------------------------------------------------------- calibracao do giro
// Soma do dx que o jogo recebeu (fisico + injetado) contra a variacao do yaw do jogo, em janelas de
// 1 s so no gameplay. contagens/grau "para a direita" = dx / -yaw.
long g_calDx = 0;
float g_calYaw = 0, g_lastYaw = 0;
bool g_haveYaw = false;
ULONGLONG g_calSince = 0;

void Calibrate(long dxThisRead) {
    float xf[12];
    if (!head::GameView(xf)) {
        g_haveYaw = false;
        g_calDx = 0;
        g_calYaw = 0;
        return;
    }
    const float yaw = headmath::YawOfRight(xf) * 57.29578f;
    if (g_haveYaw) {
        float d = yaw - g_lastYaw;
        while (d > 180) d -= 360;
        while (d < -180) d += 360;
        g_calYaw += d;
        g_calDx += dxThisRead;
    }
    g_lastYaw = yaw;
    g_haveYaw = true;
    const ULONGLONG now = GetTickCount64();
    if (!g_calSince) g_calSince = now;
    if (now - g_calSince < 1000) return;
    if (std::labs(g_calDx) >= 100 && std::fabs(g_calYaw) >= 2) {
        const float measured = g_calDx / -g_calYaw;
        const bool use = g_autoCalibrate && std::fabs(measured) > 0.2f && std::fabs(measured) < 500;
        if (use) {
            g_countsPerDeg = 0.7f * g_countsPerDeg + 0.3f * measured;
            // guarda no ini (no maximo a cada 10 s): a proxima abertura do jogo ja comeca calibrada
            static ULONGLONG saved = 0;
            if (now - saved >= 10000) {
                saved = now;
                char t[32];
                snprintf(t, sizeof(t), "%.2f", g_countsPerDeg);
                WritePrivateProfileStringA("Controls", "CountsPerDeg", t, g_iniPath);
            }
        }
        Log("giro: dx=%ld yaw=%.1f graus -> %.2f contagens/grau (em uso %.2f%s)", g_calDx, g_calYaw, measured,
            g_countsPerDeg, use ? ", ajustado" : "");
    }
    g_calSince = now;
    g_calDx = 0;
    g_calYaw = 0;
}

// ---------------------------------------------------------------- mao
struct PickInfo {
    DWORD handle = 0;
    int zone = -1;
    float d174 = 0, d188 = 0, r180 = 0, r184 = 0, reach = 0;
    float point[3] = {};  // ponto medido da zona (+0x174 ou +0x188)
};
PickInfo g_best, g_logged, g_previous;  // g_previous: a escolha do quadro anterior (#40)
float g_hand[3] = {};
bool g_handOk = false, g_handTest = false;
long g_handFrame = -1, g_frame = 0;

// Mao principal em coordenadas do jogo (1 u = 1 m): posicao da camera do jogo + yaw do jogo aplicado a
// pose relativa ao recentrar. E o termo de posicao de headmath::Compose, o mesmo caminho da cabeca.
bool HandWorld(float out[3]) {
    if (g_handFrame == g_frame) {
        memcpy(out, g_hand, sizeof(g_hand));
        return g_handOk;
    }
    g_handFrame = g_frame;
    g_handOk = false;
    float xf[12];
    if (!head::GameView(xf)) return false;
    xr::Head h;
    const bool head = xr::GetHead(&h);  // thread XR parada = mao velha: nao vale
    if (head && h.hand[PrimaryHand()].valid) {
        float q[4], off[3];
        headmath::YawQuat(headmath::YawOfRight(xf), q);
        headmath::Rotate(q, h.hand[PrimaryHand()].rel.p, off);
        for (int i = 0; i < 3; ++i) g_hand[i] = xf[9 + i] + off[i];
        g_handTest = false;
    } else if (g_testHand > 0) {
        // mao de teste: na direcao completa da vista (o mouse inclina no monitor), mais um desvio para baixo
        for (int i = 0; i < 3; ++i) g_hand[i] = xf[9 + i] - xf[6 + i] * g_testHand;
        g_hand[1] -= g_testHandDown;
        g_handTest = true;
    } else {
        return false;
    }
    memcpy(out, g_hand, sizeof(g_hand));
    g_handOk = true;
    return true;
}

float Dist(const float* a, const float* b) {
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

void LoadIni(HMODULE self) {
    DWORD n = GetModuleFileNameA(self, g_iniPath, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    char* dot = strrchr(g_iniPath, '.');
    if (!dot || dot + 5 > g_iniPath + MAX_PATH) return;
    strcpy_s(dot, g_iniPath + MAX_PATH - dot, ".ini");
    char t[32];
    GetPrivateProfileStringA("Controls", "Hand", "R", t, sizeof(t), g_iniPath);
    g_left = t[0] == 'L' || t[0] == 'l';
    GetPrivateProfileStringA("Controls", "Turn", "smooth", t, sizeof(t), g_iniPath);
    g_snap = !_stricmp(t, "snap");
    g_turnSpeedDeg = IniFloat("Controls", "TurnSpeedDeg", 120);
    g_snapDeg = IniFloat("Controls", "SnapDeg", 30);
    g_countsPerDeg = IniFloat("Controls", "CountsPerDeg", 10);
    g_autoCalibrate = IniInt("Controls", "AutoCalibrate", 1) != 0;
    g_cursorSpeed = IniFloat("Controls", "CursorSpeed", 800);
    g_injectWithoutFocus = IniInt("Controls", "InjectWithoutFocus", 1) != 0;
    g_pointer = IniInt("Controls", "Pointer", 1) != 0;
    Log("controles: Pointer=%d", g_pointer);
    g_interact = IniInt("Hands", "Interact", 1) != 0;
    g_slack = IniFloat("Hands", "ReachSlackCm", 25) / 100;
    g_sticky = IniFloat("Hands", "StickyCm", 8) / 100;
    g_point = IniInt("Hands", "Point", 0);
    g_testHand = IniFloat("Hands", "TestHandCm", 0) / 100;
    g_testHandDown = IniFloat("Hands", "TestHandDownCm", 0) / 100;
    g_handLog = IniInt("Debug", "HandLog", 1) != 0;
    Log("controles: Hand=%s Turn=%s TurnSpeedDeg=%.0f SnapDeg=%.0f CountsPerDeg=%.2f AutoCalibrate=%d "
        "CursorSpeed=%.0f InjectWithoutFocus=%d",
        g_left ? "L" : "R", g_snap ? "snap" : "smooth", g_turnSpeedDeg, g_snapDeg, g_countsPerDeg,
        g_autoCalibrate, g_cursorSpeed, g_injectWithoutFocus);
    Log("maos: StickyCm=%.0f", g_sticky * 100);
    Log("maos: Interact=%d ReachSlackCm=%.0f Point=%s TestHandCm=%.0f TestHandDownCm=%.0f HandLog=%d", g_interact,
        g_slack * 100, g_point ? "+0x188" : "+0x174", g_testHand * 100, g_testHandDown * 100, g_handLog);
}

}  // namespace

void Load(HMODULE self) { LoadIni(self); }

void Init() {
    char appdata[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("APPDATA", appdata, MAX_PATH);
    if (!n || n >= MAX_PATH) {
        Log("controles: APPDATA ausente; sem mapa de teclas");
        return;
    }
    snprintf(g_setupPath, sizeof(g_setupPath), "%s\\Games\\sherlock holmes - the awakened - remastered\\setup.ini",
             appdata);
    if (GetFileAttributesA(g_setupPath) == INVALID_FILE_ATTRIBUTES) {
        Log("controles: %s nao existe; sem mapa de teclas", g_setupPath);
        return;
    }
    const char* walk[4] = {"forward", "back", "left", "right"};
    for (int i = 0; i < 4; ++i) {
        g_walk[i] = ByAction(walk[i]);
        Log("controles: andar %s = %s", walk[i], g_walk[i].dev ? g_walk[i].name : "(sem tecla)");
    }
    for (int r = 0; r < kRoles; ++r) {
        char t[128];
        GetPrivateProfileStringA("Buttons", kRoleNames[r], kRoleDefaults[r], t, sizeof(t), g_iniPath);
        ParseBinding(static_cast<Role>(r), t);
    }
    g_ready = true;
}

// ---------------------------------------------------------------- ponteiro nos menus (#40)
// Cursor do jogo: objeto em [[0x7DA290]+8] (o leitor 0x4136A0 passa a ele os eixos do mouse, 0x426320).
// +0 ligado, +4 escala (x, y), +8/+0xC posicao, +0x10/+0x14 minimo, +0x18/+0x1C maximo (0x426230).
struct Cursor {
    bool on;
    float x, y, minX, minY, maxX, maxY, scaleX, scaleY;
};
BYTE* CursorObject() {
    __try {
        BYTE* core = *reinterpret_cast<BYTE**>(0x7DA290);
        return core ? *reinterpret_cast<BYTE**>(core + 8) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}
bool ReadCursor(BYTE* o, Cursor* c) {
    __try {
        const float* f = reinterpret_cast<const float*>(o);
        const float* scale = *reinterpret_cast<float* const*>(o + 4);
        c->on = o[0] != 0;
        c->x = f[2], c->y = f[3], c->minX = f[4], c->minY = f[5], c->maxX = f[6], c->maxY = f[7];
        c->scaleX = scale ? scale[0] : 0;
        c->scaleY = scale ? scale[1] : 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
long g_pointerWrites = 0;
float g_pointerUv[2] = {};

// No leitor do mouse, antes dos eventos: poe o cursor onde o raio da mao principal toca o painel.
void DrivePointer(const xr::Controls& c) {
    const int hp = PrimaryHand();
    if (!g_pointer || g_game || !c.pointer[hp]) return;
    BYTE* o = CursorObject();
    Cursor cur;
    if (!o || !ReadCursor(o, &cur) || !cur.on || !(cur.maxX > cur.minX) || !(cur.maxY > cur.minY)) return;
    const float u = c.pointerUv[hp][0], v = c.pointerUv[hp][1];
    const float x = cur.minX + u * (cur.maxX - cur.minX), y = cur.minY + v * (cur.maxY - cur.minY);
    __try {
        reinterpret_cast<float*>(o)[2] = x;
        reinterpret_cast<float*>(o)[3] = y;
        ++g_pointerWrites;
        g_pointerUv[0] = u;
        g_pointerUv[1] = v;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void LogCursor() {
    static ULONGLONG last = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - last < 1000) return;
    last = now;
    BYTE* o = CursorObject();
    Cursor cur;
    if (!o || !ReadCursor(o, &cur)) return;
    static Cursor logged{};
    const bool moved = std::fabs(cur.x - logged.x) > 0.5f || std::fabs(cur.y - logged.y) > 0.5f ||
                       cur.on != logged.on || cur.maxX != logged.maxX || cur.maxY != logged.maxY;
    if (!moved && !g_pointerWrites) return;
    logged = cur;
    Log("cursor: on=%d (%.1f %.1f) limites (%.0f %.0f)-(%.0f %.0f) escala %.3f %.3f %s ponteiro=%ld uv (%.2f %.2f)",
        cur.on, cur.x, cur.y, cur.minX, cur.minY, cur.maxX, cur.maxY, cur.scaleX, cur.scaleY,
        g_game ? "gameplay" : "menu", g_pointerWrites, g_pointerUv[0], g_pointerUv[1]);
    g_pointerWrites = 0;
}

void Inject(int kind, void* rgdod, DWORD cbData, DWORD* count, DWORD capacity, HRESULT* hr) {
    if (!g_ready || (kind != 1 && kind != 2) || !rgdod || !count || cbData < 16) return;
    xr::Controls c;
    const bool have = xr::GetControls(&c);
    if (have) {
        Update(c);
        if (kind == 2) DrivePointer(c);
    } else if (g_lastQpc.QuadPart) {  // controles sumiram: solta tudo
        for (int r = 0; r < kRoles; ++r)
            if (g_locked[r].dev) {
                Emit(g_locked[r], false);
                g_locked[r] = Input{};
            }
        ReleaseWalk();
        g_menuDownAt = 0;
        g_dxAcc = g_dyAcc = 0;
        memcpy(g_seenPresses, c.presses, sizeof(g_seenPresses));
        memset(g_seenDown, 0, sizeof(g_seenDown));
        g_lastQpc.QuadPart = 0;
    }
    Queue& q = g_q[kind];
    const bool ok = *hr == S_OK;
    const DWORD got = ok ? *count : 0;
    if (kind == 2) {
        LogCursor();
        long dx = 0;
        for (DWORD i = 0; i < got; ++i) {
            const DWORD* e = reinterpret_cast<const DWORD*>(static_cast<BYTE*>(rgdod) + i * cbData);
            if (e[0] == 0) dx += static_cast<long>(e[1]);
        }
        for (int i = 0; i < q.n; ++i)
            if (q.ev[i].ofs == 0) dx += static_cast<long>(q.ev[i].data);
        if (ok || g_injectWithoutFocus) Calibrate(dx);
    }
    if (!q.n) return;
    if (!ok && !(g_injectWithoutFocus && FAILED(*hr))) return;  // DI_BUFFEROVERFLOW: o jogo ignora a leitura
    DWORD room = capacity > got ? capacity - got : 0;
    int take = q.n < static_cast<int>(room) ? q.n : static_cast<int>(room);
    const DWORD t = GetTickCount();
    for (int i = 0; i < take; ++i) {
        DWORD* e = reinterpret_cast<DWORD*>(static_cast<BYTE*>(rgdod) + (got + i) * cbData);
        memset(e, 0, cbData);
        e[0] = q.ev[i].ofs;
        e[1] = q.ev[i].data;
        e[2] = t;
        e[3] = 0x7F000000u + got + i;
        if (kind == 2 && q.ev[i].ofs == 0) g_secDx += static_cast<long>(q.ev[i].data);
    }
    memmove(q.ev, q.ev + take, (q.n - take) * sizeof(Ev));
    q.n -= take;
    *count = got + take;
    *hr = S_OK;  // DI_OK
}

bool PickZone(BYTE* cam, BYTE* obj, int zone) {
    if (!g_interact || !obj || zone < 0) return false;
    __try {
        const int mode = *reinterpret_cast<const int*>(0x007DA1B8);
        if (mode != 1 || reinterpret_cast<const BYTE*>(0x0065D2DC)[mode])
            return false;  // so o gameplay 3D; o modo 2D escolhe pelo cursor
        float hand[3];
        if (!HandWorld(hand)) return false;
        const BYTE* zones = *reinterpret_cast<BYTE* const*>(obj + 0x6D0);
        if (!zones) return true;
        const BYTE* z = zones + zone * 0x1AC;
        const float* p174 = reinterpret_cast<const float*>(z + 0x174);
        const float* p188 = reinterpret_cast<const float*>(z + 0x188);
        const float r184 = *reinterpret_cast<const float*>(z + 0x184);
        const float r180 = *reinterpret_cast<const float*>(z + 0x180);
        float d174 = Dist(hand, p174), d188 = Dist(hand, p188);
        const DWORD id = *reinterpret_cast<const DWORD*>(obj + 4);
        const DWORD handle = (id & 0xFFFFFF) | (static_cast<DWORD>(zone) << 24);
        // #40: a zona do quadro anterior leva vantagem (StickyCm): segura no limite do alcance e so perde
        // para uma vizinha claramente mais perto. As distancias guardadas ja sao as efetivas.
        if (handle == g_previous.handle) {
            d174 -= g_sticky;
            d188 -= g_sticky;
        }
        const float d = g_point ? d188 : d174;
        const float reach = std::sqrt(r184 > 0 ? r184 : 0) + g_slack;
        if (!(d <= reach)) return true;
        DWORD* slot = reinterpret_cast<DWORD*>(cam + 0x39C);
        // 0x4F3780 zera +0x39C a cada quadro: vazio = primeira zona aceita no quadro
        if (*slot && g_best.handle && d >= (g_point ? g_best.d188 : g_best.d174)) return true;
        *slot = handle;
        g_best.handle = *slot;
        g_best.zone = zone;
        g_best.d174 = d174;
        g_best.d188 = d188;
        g_best.r180 = r180;
        g_best.r184 = r184;
        g_best.reach = reach;
        memcpy(g_best.point, g_point ? p188 : p174, sizeof(g_best.point));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

void OnPresent() {
    ++g_frame;
    if (!g_handLog) {  // a escolha vale um quadro, com ou sem log
        g_previous = g_best;
        g_best = PickInfo{};
        return;
    }
    // o objeto escolhido pela mao, quando muda (o valor fica em g_best ate outro quadro escolher)
    static long quiet = 0;
    if (g_best.handle && (g_best.handle != g_logged.handle || g_best.zone != g_logged.zone)) {
        Log("mao-pick: handle=%08lX zona=%d d174=%.2f d188=%.2f r180=%.2f sqrt184=%.2f alcance=%.2f mao=(%.2f %.2f %.2f)%s",
            g_best.handle, g_best.zone, g_best.d174, g_best.d188, g_best.r180,
            std::sqrt(g_best.r184 > 0 ? g_best.r184 : 0), g_best.reach, g_hand[0], g_hand[1], g_hand[2],
            g_handTest ? " (mao de teste)" : "");
        g_logged = g_best;
        quiet = 0;
    } else if (!g_best.handle && g_logged.handle && ++quiet > 10) {
        Log("mao-pick: nada ao alcance da mao");
        g_logged = PickInfo{};
    }
    if (g_best.handle) quiet = 0;
    g_previous = g_best;
    g_best = PickInfo{};
    static ULONGLONG last = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - last < 1000) return;
    last = now;
    float xf[12];
    if (g_handOk && head::GameView(xf))
        Log("mao: (%.2f %.2f %.2f) camera (%.2f %.2f %.2f)%s", g_hand[0], g_hand[1], g_hand[2], xf[9], xf[10], xf[11],
            g_handTest ? " teste" : "");
    if (g_secPress || g_secDx) Log("controles: apertos=%ld dx injetado=%ld", g_secPress, g_secDx);
    g_secPress = g_secDx = 0;
}

bool ActionPoint(float out[3]) {
    const PickInfo& p = g_best.handle ? g_best : g_previous;
    if (!p.handle) return false;
    memcpy(out, p.point, sizeof(p.point));
    return true;
}

}  // namespace controls
