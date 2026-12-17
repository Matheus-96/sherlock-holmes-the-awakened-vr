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
const float kDeg = 57.29578f;

bool g_enabled = true, g_stereoIni = true, g_bodyFollows = true, g_testTwoPasses = false;
float g_testYaw = 0;  // radianos; diferente de 0 = cabeca falsa, sem headset

// yaw da cabeca para o andar; vale do CamSet de um quadro ate o do seguinte
float g_bodyYaw = 0;

// quadro em montagem
BYTE* g_cam = nullptr;  // camera do primeiro CamSet por quadro
double g_time = 0;      // copia do argumento de tempo desse CamSet (o original morre com a pilha)
bool g_apply = false, g_world = false;
bool g_broken = false;  // projecao ilegivel: a camera deixa de seguir a cabeca
bool g_wide = false;    // alargar o FOV nos CamSet desta camera
bool g_drawingHead = false;  // dentro do RenderFrame de um quadro da vista pela cabeca (#40)
int g_eye = -1;         // olho em desenho: a projecao dele entra em +0x19C
float g_coverH = 0, g_coverV = 0;  // meias tangentes que contem os dois olhos
xr::Head g_head;
xr::FrameTag g_tag;
ULONGLONG g_eligibleSince = 0;
const char* g_reason = "inicio";

// ultima troca feita: quando o jogo "mantem o anterior" (fontes 0 e 1) devolvemos o original
float g_orig[12], g_out[12];
bool g_haveOut = false;

std::atomic<float> g_gameYawDeg{0}, g_headYawDeg{0};

// transform do jogo (sem a cabeca) do ultimo CamSet por quadro da camera do jogador (#39): as maos
// vao ao mundo por ele. So a thread do jogo escreve e le.
float g_view[12];
bool g_viewFps = false;  // camera em 1a pessoa no gameplay (Blocked == nullptr)
ULONGLONG g_viewAt = 0;
std::atomic<long> g_walkSteps[2];
std::atomic<long> g_applied{0}, g_stereoFrames{0}, g_pass1Us{0}, g_pass2Us{0};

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

// Cabeca falsa (teste sem headset): yaw fixo, olhos a 64 mm com o FOV medido no Quest 2 (02-runtime).
void FakeHead(xr::Head* h) {
    *h = xr::Head{};
    headmath::YawQuat(g_testYaw, h->rel.q);
    h->local = h->rel;
    const float fov[2][4] = {{-49, 45, 48, -50}, {-45, 49, 48, -50}};
    for (int i = 0; i < 2; ++i) {
        headmath::Pose inHead;
        inHead.p[0] = i ? 0.032f : -0.032f;
        h->eye[i].local = h->eye[i].rel = headmath::Chain(h->rel, inHead);
        for (int j = 0; j < 4; ++j) h->eye[i].tan[j] = std::tan(fov[i][j] / kDeg);
    }
    h->eyes = true;
}

void Decide(const BYTE* cam) {
    g_apply = false;
    const char* why = !g_enabled ? "desligada no ini" : g_broken ? "projecao estranha" : Blocked(cam);
    if (!why) {
        if (g_testYaw != 0)
            FakeHead(&g_head);
        else if (!xr::GetHead(&g_head))
            why = "sem pose do headset";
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
    g_wide = g_apply && g_head.eyes;
    g_bodyYaw = g_apply && g_bodyFollows ? headmath::YawOfQuat(g_head.rel.q) : 0;
    if (g_wide) headmath::Cover(g_head.eye[0].tan, g_head.eye[1].tan, &g_coverH, &g_coverV);
}

IDirect3DDevice9* Device() {
    __try {
        const BYTE* video = *reinterpret_cast<const BYTE* const*>(0x007DA298);
        return video ? *reinterpret_cast<IDirect3DDevice9* const*>(video + 0x5C0) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// Fecha a cena da primeira passada e guarda o olho esquerdo. Se falhar, a cena volta a ficar aberta:
// o EndAndPresent do jogo nao apresenta quando o EndScene dele falha.
bool KeepLeft() {
    IDirect3DDevice9* dev = Device();
    if (!dev || FAILED(dev->EndScene())) return false;
    if (xr::CaptureLeft(dev)) return true;
    dev->BeginScene();
    return false;
}

// Segunda passada sem avancar o que anda por delta: os tres deltas do relogio do jogo vao a zero.
struct FrozenTime {
    double* delta[3] = {};
    double saved[3] = {};
    FrozenTime() {
        __try {
            BYTE* clock = *reinterpret_cast<BYTE**>(0x007DA268);
            const int offsets[3] = {0x28, 0xB8, 0x158};
            for (int i = 0; clock && i < 3; ++i) {
                delta[i] = reinterpret_cast<double*>(clock + offsets[i]);
                saved[i] = *delta[i];
                *delta[i] = 0;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    ~FrozenTime() {
        for (int i = 0; i < 3; ++i)
            if (delta[i]) *delta[i] = saved[i];
    }
};

long MicrosSince(const LARGE_INTEGER& start) {
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    return static_cast<long>((now.QuadPart - start.QuadPart) * 1000000 / freq.QuadPart);
}

void CameraForEye(const Engine& game, int eye) {
    float xf[12];
    headmath::Compose(g_orig, g_head.eye[eye].rel, xf);
    g_eye = eye;
    game.camSet(g_cam, xf, &g_time);
}

// A imagem mono e a do FOV que o jogo montou neste CamSet.
bool MonoTag() {
    __try {
        const float* proj = reinterpret_cast<const float*>(g_cam + 0x19C);
        const float x = proj[0], y = proj[5];
        if (!(x > 0.1f && x < 10 && y > 0.1f && y < 10)) return false;
        for (xr::Eye& e : g_tag.eye) {
            e.local = g_head.local;
            e.tan[0] = -1 / x;
            e.tan[1] = 1 / x;
            e.tan[2] = 1 / y;
            e.tan[3] = -1 / y;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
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
    g_stereoIni = GetPrivateProfileIntA("Head", "Stereo", 1, path) != 0;
    g_bodyFollows = GetPrivateProfileIntA("Head", "BodyYaw", 1, path) != 0;
    g_testTwoPasses = GetPrivateProfileIntA("Head", "TestTwoPasses", 0, path) != 0;
    // GetPrivateProfileInt nao aceita negativo de forma documentada: le como texto
    char text[16];
    GetPrivateProfileStringA("Head", "TestYawDeg", "0", text, sizeof(text), path);
    const int deg = atoi(text);
    g_testYaw = deg / kDeg;
    Log("cabeca: View=%d Stereo=%d BodyYaw=%d TestYawDeg=%d TestTwoPasses=%d", g_enabled,
        g_stereoIni, g_bodyFollows, deg, g_testTwoPasses);
}

const float* CamSet(BYTE* cam, const float* xf, DWORD ret, const double* time) {
    if (ret != kPerFrameCamSet) return xf;
    // O mesmo retorno serve a outras cameras (screenshot): so a primeira do quadro decide.
    if (!g_cam) {
        g_cam = cam;
        __try {
            g_time = *time;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_time = 0;
        }
        Decide(cam);
    }
    if (cam != g_cam) return xf;
    __try {
        float game[12];
        const bool kept = g_haveOut && !memcmp(xf, g_out, sizeof(g_out));
        memcpy(game, kept ? g_orig : xf, sizeof(game));
        memcpy(g_view, game, sizeof(g_view));
        g_viewFps = Blocked(cam) == nullptr;
        g_viewAt = GetTickCount64();
        if (!g_apply) {
            if (!kept) return xf;
            g_haveOut = false;
            memcpy(g_out, game, sizeof(game));
            return g_out;
        }
        memcpy(g_orig, game, sizeof(game));
        headmath::Compose(game, g_head.rel, g_out);
        g_haveOut = true;
        g_gameYawDeg = headmath::YawOfRight(game) * kDeg;
        g_headYawDeg = headmath::YawOfQuat(g_head.rel.q) * kDeg;
        return g_out;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_apply = g_wide = false;
        g_reason = "memoria";
        return xf;
    }
}

bool GameView(float xf[12]) {
    if (!g_viewFps || GetTickCount64() - g_viewAt > 200) return false;
    memcpy(xf, g_view, sizeof(g_view));
    return true;
}

bool HeadPose(headmath::Pose* rel, float game[12]) {
    if (!g_cam || !g_apply || !g_haveOut) return false;
    *rel = g_head.rel;
    memcpy(game, g_orig, sizeof(g_orig));
    return true;
}

bool HandPose(int side, headmath::Pose* world) {
    if (side < 0 || side > 1 || !g_cam || !g_apply || !g_haveOut || !g_head.hand[side].valid) return false;
    const headmath::Pose& rel = g_head.hand[side].rel;
    float yaw[4], off[3];
    headmath::YawQuat(headmath::YawOfRight(g_orig), yaw);
    headmath::Mul(yaw, rel.q, world->q);
    headmath::Rotate(yaw, rel.p, off);
    for (int i = 0; i < 3; ++i) world->p[i] = g_orig[9 + i] + off[i];
    return true;
}

void WalkDirection(float* dir, int path) {
    if (g_bodyYaw == 0) return;
    __try {
        if (dir[0] == 0 && dir[1] == 0 && dir[2] == 0) return;  // parado
        headmath::TurnVector(dir, g_bodyYaw);
        ++g_walkSteps[path];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_bodyYaw = 0;
    }
}

// O tipo da camada segue o que foi desenhado: so e "da cabeca" se a camera a recebeu e o mundo foi
// desenhado.
bool RenderFrame(const Engine& game, void* core) {
    const bool headView = g_cam && g_apply && g_haveOut;
    const bool stereo = headView && g_wide && g_stereoIni;
    LARGE_INTEGER start;
    QueryPerformanceCounter(&start);
    g_world = false;
    g_drawingHead = headView;
    if (stereo) CameraForEye(game, 0);
    bool ok = game.renderFrame(core);
    if (g_testTwoPasses && !headView && ok && KeepLeft()) {  // exercita a reentrada no menu
        ok = game.renderFrame(core);
        g_tag.stereo = ok;
    }
    if (!headView) {
        g_drawingHead = false;
        return ok;
    }

    if (!g_world) {
        g_reason = "sem mundo no quadro";
    } else if (stereo && ok && KeepLeft()) {
        g_pass1Us += MicrosSince(start);
        QueryPerformanceCounter(&start);
        g_world = false;
        {
            const FrozenTime frozen;
            CameraForEye(game, 1);
            ok = game.renderFrame(core);
        }
        g_pass2Us += MicrosSince(start);
        if (ok && g_world) {
            g_tag.head = g_tag.stereo = true;
            for (int i = 0; i < 2; ++i) g_tag.eye[i] = g_head.eye[i];
            ++g_stereoFrames;
        } else {
            g_reason = "segunda passada sem mundo";
        }
    } else if (stereo) {
        g_reason = "sem captura do olho esquerdo";  // so ha a imagem de um olho: vai para o painel
    } else if (MonoTag()) {
        g_tag.head = true;
    } else {
        g_broken = true;
        g_reason = "projecao estranha";
    }
    // fora do desenho a camera volta ao centro da cabeca, com o FOV do jogo
    g_eye = -1;
    g_drawingHead = false;
    g_wide = false;
    game.camSet(g_cam, g_out, &g_time);
    return ok;
}

namespace {
float* g_aspect = nullptr;  // largura e altura do video, trocadas so durante 0x4F30E0
float g_savedAspect[2];
BYTE g_savedFixed = 0;
}  // namespace

void BeforeFov(const BYTE* cam, float* fovDeg) {
    if (!g_wide || cam != g_cam) return;
    __try {
        BYTE* video = *reinterpret_cast<BYTE**>(0x007DA298);
        if (!video) return;
        g_aspect = reinterpret_cast<float*>(video + 0x14);
        g_savedAspect[0] = g_aspect[0];
        g_savedAspect[1] = g_aspect[1];
        g_savedFixed = *reinterpret_cast<BYTE*>(0x007D3DB4);  // ligado = aspecto fixo em 1,25
        g_aspect[0] = g_coverH;
        g_aspect[1] = g_coverV;
        *reinterpret_cast<BYTE*>(0x007D3DB4) = 0;
        *fovDeg = 2 * std::atan(g_coverH) * kDeg;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_aspect = nullptr;
    }
}

void AfterFov() {
    if (!g_aspect) return;
    g_aspect[0] = g_savedAspect[0];
    g_aspect[1] = g_savedAspect[1];
    *reinterpret_cast<BYTE*>(0x007D3DB4) = g_savedFixed;
    g_aspect = nullptr;
}

bool DrawingEye(float tan[4], float off[3]) {
    if (g_eye < 0) return false;
    const xr::Eye& e = g_head.eye[g_eye];
    for (int i = 0; i < 4; ++i) tan[i] = e.tan[i];
    const headmath::Pose& h = g_head.local;
    const float inv[4] = {-h.q[0], -h.q[1], -h.q[2], h.q[3]};
    const float d[3] = {e.local.p[0] - h.p[0], e.local.p[1] - h.p[1], e.local.p[2] - h.p[2]};
    headmath::Rotate(inv, d, off);
    return true;
}

bool DrawingHeadView() { return g_drawingHead; }

bool EyeTangents(const float world[3], float t[2]) {
    if (g_eye < 0) return false;
    float xf[12];  // o mesmo transform que CameraForEye passou ao CamSet: direita, cima, tras, posicao
    headmath::Compose(g_orig, g_head.eye[g_eye].rel, xf);
    const float d[3] = {world[0] - xf[9], world[1] - xf[10], world[2] - xf[11]};
    const float x = d[0] * xf[0] + d[1] * xf[1] + d[2] * xf[2];
    const float y = d[0] * xf[3] + d[1] * xf[4] + d[2] * xf[5];
    const float z = d[0] * xf[6] + d[1] * xf[7] + d[2] * xf[8];
    if (z > -0.05f) return false;
    t[0] = x / -z;
    t[1] = y / -z;
    return true;
}

void AfterProjection(BYTE* cam) {
    if (g_eye < 0 || cam != g_cam) return;
    const float* t = g_head.eye[g_eye].tan;
    headmath::EyeProjection(reinterpret_cast<float*>(cam + 0x19C), t[0], t[1], t[2], t[3]);
}

void RenderWorld() { g_world = true; }

xr::FrameTag EndFrame() {
    const xr::FrameTag tag = g_tag;
    if (!g_cam) {  // tela 2D, carregamento, menu
        g_eligibleSince = 0;
        g_bodyYaw = 0;
        g_reason = "sem CamSet";
    }
    static int last = 0;  // 0 painel, 1 mono, 2 estereo
    static ULONGLONG window = 0;
    static int lines = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - window >= 1000) {
        window = now;
        lines = 0;
    }
    const int kind = !tag.head ? 0 : tag.stereo ? 2 : 1;
    if (kind != last && lines < 10) {
        ++lines;
        last = kind;
        const float* t = tag.eye[0].tan;
        if (kind)
            Log("vista: cabeca %s (olho esquerdo L%.1f R%.1f U%.1f D%.1f, frustum %.1f x %.1f graus)",
                kind == 2 ? "estereo" : "mono", std::atan(t[0]) * kDeg, std::atan(t[1]) * kDeg,
                std::atan(t[2]) * kDeg, std::atan(t[3]) * kDeg, 2 * std::atan(g_coverH) * kDeg,
                2 * std::atan(g_coverV) * kDeg);
        else
            Log("vista: painel (%s)", g_reason ? g_reason : "?");
    }
    if (tag.head) ++g_applied;
    g_cam = nullptr;
    g_apply = g_world = g_wide = false;
    g_eye = -1;
    g_tag = xr::FrameTag{};
    return tag;
}

void LogSecond() {
    const long n = g_applied.exchange(0);
    const long s = g_stereoFrames.exchange(0);
    const long p1 = g_pass1Us.exchange(0), p2 = g_pass2Us.exchange(0);
    const long walkA = g_walkSteps[0].exchange(0), walkB = g_walkSteps[1].exchange(0);
    // yawjogo com o mouse parado tem de ficar parado: se andar sozinho, a vista esta realimentando.
    // andar = passos virados pela cabeca, por caminho (0x5866A0 / 0x584AB0)
    if (n)
        Log("cabeca: quadros=%ld yawjogo=%.2f yawcabeca=%.2f andar=%ld/%ld", n, g_gameYawDeg.load(),
            g_headYawDeg.load(), walkA, walkB);
    if (s) Log("estereo: quadros=%ld passada1=%.2fms passada2=%.2fms", s, p1 / 1000.0 / s, p2 / 1000.0 / s);
}

}  // namespace head
