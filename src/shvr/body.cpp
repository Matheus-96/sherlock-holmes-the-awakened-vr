// Corpo do Sherlock em 1a pessoa (#41). Enderecos validos so para o game.exe de SHA-1 68cd30df...
//
// 0x4641E0 (visibilidade do ator) sai cedo, sem marcar o ator como visivel, para o personagem
// principal quando DAT_007DA1AC tem o bit 0x20 (camera de 1a pessoa). Durante a chamada para ele,
// no modo Game, o hook apaga esse bit; a visibilidade e o skinning normais fazem o resto. Na mesma
// janela apaga o bit 0x4 ("mostrada", o mesmo de element_hide) das partes de [Body] HideParts, que
// assim nao sao desenhadas. Os bits voltam na saida. docs/07-corpo-ik.md, "Segunda sessao Frida".
#include "body.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "armik.h"
#include "head.h"
#include "log.h"

namespace body {
namespace {

const DWORD kVisibility = 0x004641E0;  // stdcall(ator), ret 4; o chamador testa so AL
const BYTE kPrologue[16] = {0x83, 0xEC, 0x70, 0x53, 0x55, 0x8B, 0x6C, 0x24,
                            0x7C, 0x8B, 0x85, 0x48, 0x01, 0x00, 0x00, 0x56};
volatile DWORD* const kCamFlags = reinterpret_cast<volatile DWORD*>(0x007DA1AC);
const volatile int* const kCamMode = reinterpret_cast<const volatile int*>(0x007DA1B8);
const DWORD kFirstPerson = 0x20;      // DAT_007DA1AC: camera de 1a pessoa
const DWORD kMainCharacter = 0x20000; // ator+0x148
const DWORD kShown = 0x4;             // parte+0xC
const int kModeGame = 1;

// Ator: flags +0x148, modelo +0x4BC, partes +0x6C0 (passo 0x3DC, flags +0xC), contagem +0x6C8.
// Modelo: recurso em +0xC (objeto em [+0xC], carregado com +0x90 bit 0x2); no objeto, elementos em
// +0x40 (passo 0x420, nome em +0), contagem em +0x48. O indice do elemento e o da parte (0x462480 ->
// 0x462580, o caminho de element_hide).
const int kPartStride = 0x3DC;
const int kElementStride = 0x420;
const int kMaxParts = 64;
const int kMaxHide = 8;
const int kNameLen = 64;

bool g_show = false;
char g_hideNames[kMaxHide][kNameLen];
int g_hideNameCount = 0;

using VisibilityFn = DWORD(__stdcall*)(BYTE* actor);
VisibilityFn g_orig = nullptr;

// Partes a esconder do ultimo ator resolvido (so na thread do jogo).
const BYTE* g_actor = nullptr;
const BYTE* g_modelObj = nullptr;
int g_hideIdx[kMaxHide];
int g_hideCount = 0;
// O corpo so aparece com o primeiro nome de HideParts achado (a cabeca): a camera fica 0,11 m acima
// do osso da cabeca, dentro da malha. Sem nomes na lista, aparece sempre.
bool g_ready = false;

volatile LONG g_calls, g_shown, g_partsHidden, g_flagsChanged;

// ---------------------------------------------------------------- so os bracos ([Body] ArmsOnly)
// Ossos do ator em *(ator+0x520) (passo 0x1D8, nome em +0), contagem em +0x528; matriz final 3x4 em
// +0x154 (base em +0x154..+0x177, posicao em +0x178), no espaco do modelo. O skinning (0x460E40 ->
// 0x45E0C0) le essa matriz dentro de cada passada de RenderFrame, depois da visibilidade.
// Nos ossos fora do braco, zerar a base e manter a posicao colapsa os vertices sobre a junta: tronco,
// pernas e cabeca viram linhas sobre o esqueleto. A matriz original volta no fim do RenderFrame, e a
// logica do jogo nao ve a mudanca. docs/07-corpo-ik.md.
const int kBoneStride = 0x1D8;
const int kMaxBones = 96;
const int kMatrixFloats = 12;
bool g_armsOnly = true;
bool g_keepClavicles = true;

const BYTE* g_bonesActor = nullptr;  // ator para o qual g_collapse foi montada
const BYTE* g_bonesArray = nullptr;
int g_collapse[kMaxBones];
int g_collapseCount = 0;

BYTE* g_collapsedActor = nullptr;  // dono das matrizes guardadas, a devolver no fim do RenderFrame
float g_saved[kMaxBones][kMatrixFloats];
bool g_savedValid[kMaxBones];
LONG g_frame = 0;        // RenderFrames terminados
LONG g_seenFrame = -2;   // ultimo RenderFrame em que a visibilidade mostrou o corpo
volatile LONG g_collapsedBones;

bool KeptBone(const char* name) {
    static const char* const kArm[] = {" upperarm", " forearm", " hand", " finger"};
    for (const char* k : kArm)
        if (strstr(name, k)) return true;
    if (g_keepClavicles && strstr(name, " clavicle")) return true;
    return !strcmp(name, "bip01") || !strcmp(name, "root");  // sem vertices: ficam como estao
}

// Monta a lista de ossos a colapsar, uma vez por ator (ou quando o vetor de ossos muda).
bool ResolveBones(BYTE* actor) {
    const BYTE* bones = *reinterpret_cast<BYTE* const*>(actor + 0x520);
    const int count = *reinterpret_cast<const int*>(actor + 0x528);
    if (!bones || count <= 0 || count > kMaxBones) return false;
    if (actor == g_bonesActor && bones == g_bonesArray) return g_collapseCount > 0;
    g_bonesActor = actor;
    g_bonesArray = bones;
    g_collapseCount = 0;
    int kept = 0;
    for (int i = 0; i < count; ++i) {
        char name[33];
        strncpy_s(name, reinterpret_cast<const char*>(bones + i * kBoneStride), _TRUNCATE);
        if (KeptBone(name)) ++kept;
        else g_collapse[g_collapseCount++] = i;
    }
    Log("corpo: so os bracos: %d ossos colapsados, %d mantidos (clavicula %s)", g_collapseCount, kept,
        g_keepClavicles ? "mantida" : "colapsada");
    return g_collapseCount > 0;
}

bool ZeroBasis(const float* m) {
    for (int i = 0; i < 9; ++i)
        if (m[i] != 0.0f) return false;
    return true;
}

// Idempotente: so guarda e colapsa os ossos cuja base nao esta zerada. Roda no comeco do RenderFrame
// (BeginFrame, os dois olhos) e de novo na visibilidade: se o jogo refez as matrizes no meio do quadro,
// colapsa de novo e guarda os valores novos, que sao os devolvidos no fim.
void CollapseBones(BYTE* actor) {
    if (!g_armsOnly) return;
    if (g_collapsedActor != actor) {  // outro ator, ou um RenderFrame sem EndFrame: nada a devolver
        g_collapsedActor = nullptr;
        memset(g_savedValid, 0, sizeof(g_savedValid));
    }
    const BYTE* before = g_bonesArray;
    if (!ResolveBones(actor)) return;
    if (g_bonesArray != before) memset(g_savedValid, 0, sizeof(g_savedValid));
    BYTE* bones = *reinterpret_cast<BYTE**>(actor + 0x520);
    int n = 0;
    for (int k = 0; k < g_collapseCount; ++k) {
        float* m = reinterpret_cast<float*>(bones + g_collapse[k] * kBoneStride + 0x154);
        if (ZeroBasis(m)) continue;
        memcpy(g_saved[k], m, sizeof(g_saved[k]));
        g_savedValid[k] = true;
        memset(m, 0, 9 * sizeof(float));  // base 3x3; a posicao (m[9..11]) fica
        ++n;
    }
    if (n) {
        g_collapsedActor = actor;
        InterlockedExchangeAdd(&g_collapsedBones, n);
    }
}

// ---------------------------------------------------------------- corpo segue a cabeca ([Body] Follow)
// A camera e as maos somam a pose do headset; o ator so anda pelo analogico. Andar ou girar no quarto
// deixava o corpo para tras e esticava os bracos. Durante o RenderFrame, todos os ossos recebem o
// transform armik::BodyFollow: o corpo vai com o pescoco e gira atras da cabeca. Roda antes do colapso
// e da IK, que guardam as matrizes ja movidas; volta por ultimo no fim do RenderFrame. O ator, a
// colisao e a logica do jogo nao mudam. docs/07-corpo-ik.md.
const float kRadToDeg = 57.29578f;
bool g_follow = true;                        // [Body] Follow
bool g_followHeight = true;                  // [Body] FollowHeight
float g_followDead = 30 * 0.01745329252f;    // [Body] FollowYawDeg; < 0 = o tronco nao gira
float g_neck[3] = {0, -0.10f, 0.08f};        // [Body] NeckCm: pescoco no espaco da cabeca (m)

float g_bodyYaw = 0;       // giro do tronco em relacao ao yaw do jogo
LONG g_bodyYawFrame = -2;  // ultimo RenderFrame em que foi atualizado
armik::Rigid g_fol;        // transform do quadro
BYTE* g_folActor = nullptr;
const BYTE* g_folArray = nullptr;
int g_folCount = 0;
int g_folSentinel = 0;              // osso que denuncia o jogo refazendo o esqueleto (pelvis)
const BYTE* g_folSentinelArray = nullptr;
float g_folSaved[kMaxBones][kMatrixFloats];
float g_folWritten[3];              // posicao escrita no osso sentinela
float g_folLastT[3], g_folLastYaw = 0, g_folLastHead = 0;
volatile LONG g_folFrames, g_folRedone;

// Linhas de ator+0x1E8, so se forem uma rotacao.
bool ActorRows(const BYTE* actor, float a[12]) {
    memcpy(a, actor + 0x1E8, sizeof(float) * 12);
    for (int r = 0; r < 3; ++r)
        if (std::fabs(armik::Len(a + 3 * r) - 1) > 0.01f) return false;
    return true;
}

// Guarda e move todos os ossos com g_fol.
bool FollowApply(BYTE* actor) {
    BYTE* bones = *reinterpret_cast<BYTE**>(actor + 0x520);
    const int count = *reinterpret_cast<const int*>(actor + 0x528);
    if (!bones || count <= 0 || count > kMaxBones) return false;
    if (bones != g_folSentinelArray) {
        g_folSentinelArray = bones;
        g_folSentinel = 0;
        for (int i = 0; i < count; ++i)
            if (!strncmp(reinterpret_cast<const char*>(bones + i * kBoneStride), "bip01 pelvis", 32)) g_folSentinel = i;
    }
    for (int i = 0; i < count; ++i) {
        float* m = reinterpret_cast<float*>(bones + i * kBoneStride + 0x154);
        memcpy(g_folSaved[i], m, sizeof(g_folSaved[i]));
        armik::RigidBone(g_fol, m, m);
    }
    memcpy(g_folWritten, reinterpret_cast<float*>(bones + g_folSentinel * kBoneStride + 0x154) + 9,
           sizeof(g_folWritten));
    g_folActor = actor;
    g_folArray = bones;
    g_folCount = count;
    return true;
}

// Comeco do RenderFrame: transform do quadro e ossos movidos.
void FollowBegin(BYTE* actor) {
    if (!g_follow) return;
    headmath::Pose rel;
    float game[12], a[12];
    if (!head::HeadPose(&rel, game) || !ActorRows(actor, a)) return;
    const float headYaw = headmath::YawOfQuat(rel.q);
    if (g_followDead < 0) g_bodyYaw = 0;
    else if (g_bodyYawFrame != g_frame - 1) g_bodyYaw = headYaw;  // volta ao corpo: comeca alinhado
    else g_bodyYaw = armik::FollowYaw(g_bodyYaw, headYaw, g_followDead);
    g_bodyYawFrame = g_frame;
    armik::BodyFollow(a, game, rel, g_neck, g_followHeight, g_bodyYaw, &g_fol);
    if (!FollowApply(actor)) return;
    memcpy(g_folLastT, g_fol.t, sizeof(g_folLastT));
    g_folLastYaw = g_bodyYaw;
    g_folLastHead = headYaw;
    InterlockedIncrement(&g_folFrames);
}

// Na visibilidade, antes do colapso e da IK: se o jogo refez o esqueleto desde o comeco do quadro, o
// sentinela voltou ao lugar da animacao; guarda os ossos novos e move de novo.
void FollowRedo(BYTE* actor) {
    if (actor != g_folActor || *reinterpret_cast<BYTE* const*>(actor + 0x520) != g_folArray) return;
    const float* p = reinterpret_cast<const float*>(g_folArray + g_folSentinel * kBoneStride + 0x154) + 9;
    if (!memcmp(p, g_folWritten, sizeof(g_folWritten))) return;
    if (FollowApply(actor)) InterlockedIncrement(&g_folRedone);
}

// Fim do RenderFrame, depois de IK e colapso: devolve as matrizes da animacao.
void FollowEnd() {
    BYTE* actor = g_folActor;
    g_folActor = nullptr;
    if (!actor) return;
    __try {
        BYTE* bones = *reinterpret_cast<BYTE**>(actor + 0x520);
        if (bones != g_folArray) return;  // o vetor mudou dentro do quadro: nao escreve
        for (int i = 0; i < g_folCount; ++i)
            memcpy(bones + i * kBoneStride + 0x154, g_folSaved[i], sizeof(g_folSaved[i]));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// ---------------------------------------------------------------- IK dos bracos ([Body] ArmIK)
// As maos seguem os controles: braco, antebraco e mao resolvidos por armik::Solve no espaco do modelo,
// e os dedos levados junto com a mao (armik::Rebase). Escreve a matriz final +0x154 no comeco do
// RenderFrame (os dois olhos); refaz na visibilidade se o jogo refez os ossos no meio do quadro; as
// matrizes da animacao voltam no fim do RenderFrame. Transform do ator em ator+0x1E8 (linhas: frente,
// cima, direita; posicao em +0x20C), observado na quarta sessao Frida. docs/07-corpo-ik.md.
const int kMaxHandChildren = 24;
const float kDegToRad = 0.01745329252f;
bool g_armIK = false;
float g_ikPitch = 45 * kDegToRad;            // [Body] HandPitchDeg
float g_ikWrist[3] = {-0.06f, 0.0f, 0.03f};  // [Body] WristOffsetCm: dedos, polegar, dorso (m)
float g_ikTwist = 0.5f;                      // [Body] ForearmTwist
float g_ikTestCm = 0;                        // [Body] ArmIKTestCm: maos falsas sem headset
float g_ikScale = 1.15f;                     // [Body] ArmScale: tamanho do braco e da mao

struct Arm {
    int upper = -1, fore = -1, hand = -1;
    int children[kMaxHandChildren];  // descendentes da mao (dedos)
    int childCount = 0;
};
Arm g_arm[2];  // 0 = esquerda, 1 = direita (como xr::Head::hand)
const BYTE* g_armActor = nullptr;
const BYTE* g_armBones = nullptr;
bool g_armOk = false;

struct SavedBone {
    int bone;
    float m[kMatrixFloats];
};
BYTE* g_ikActor = nullptr;  // dono das matrizes guardadas, a devolver no fim do RenderFrame
SavedBone g_ikSaved[2][3 + kMaxHandChildren];
int g_ikSavedCount[2];
bool g_ikHave[2];                    // lado escrito neste quadro
float g_ikTarget[2][kMatrixFloats];  // alvo do quadro no espaco do modelo: eixos e pulso
float g_ikWritten[2][kMatrixFloats]; // matriz da mao escrita: se mudar, o jogo refez os ossos
float g_ikLastTarget[3], g_ikLastReach = 0;
volatile LONG g_ikFrames, g_ikHands[2], g_ikOutOfReach[2], g_ikRedone, g_ikFailed;

float* BoneMatrix(BYTE* bones, int i) { return reinterpret_cast<float*>(bones + i * kBoneStride + 0x154); }

// Indices de braco, antebraco, mao e descendentes da mao (pai em +0x1C8), uma vez por ator.
bool ResolveArms(BYTE* actor) {
    const BYTE* bones = *reinterpret_cast<BYTE* const*>(actor + 0x520);
    const int count = *reinterpret_cast<const int*>(actor + 0x528);
    if (!bones || count <= 0 || count > kMaxBones) return false;
    if (actor == g_armActor && bones == g_armBones) return g_armOk;
    g_armActor = actor;
    g_armBones = bones;
    g_armOk = true;
    static const char* const kSide[2] = {"l", "r"};
    for (int s = 0; s < 2; ++s) {
        Arm& arm = g_arm[s];
        arm = Arm{};
        char want[3][32];
        snprintf(want[0], sizeof(want[0]), "bip01 %s upperarm", kSide[s]);
        snprintf(want[1], sizeof(want[1]), "bip01 %s forearm", kSide[s]);
        snprintf(want[2], sizeof(want[2]), "bip01 %s hand", kSide[s]);
        int* slot[3] = {&arm.upper, &arm.fore, &arm.hand};
        for (int i = 0; i < count; ++i)
            for (int k = 0; k < 3; ++k)
                if (!strncmp(reinterpret_cast<const char*>(bones + i * kBoneStride), want[k], 32)) *slot[k] = i;
        if (arm.hand >= 0)
            for (int i = 0; i < count; ++i) {
                int p = i;
                for (int step = 0; step < 8 && p >= 0 && p < count && p != arm.hand; ++step)
                    p = *reinterpret_cast<const short*>(bones + p * kBoneStride + 0x1C8);
                if (p == arm.hand && i != arm.hand && arm.childCount < kMaxHandChildren)
                    arm.children[arm.childCount++] = i;
            }
        if (arm.upper < 0 || arm.fore < 0 || arm.hand < 0) g_armOk = false;
        Log("corpo: IK braco %s: upperarm=%d forearm=%d hand=%d dedos=%d", kSide[s], arm.upper, arm.fore,
            arm.hand, arm.childCount);
    }
    return g_armOk;
}

// Resolve um lado com o alvo g_ikTarget[s] e escreve. Guarda antes as matrizes atuais (as da animacao,
// ou as que o jogo refez no meio do quadro).
bool ApplyArm(BYTE* actor, int s) {
    BYTE* bones = *reinterpret_cast<BYTE**>(actor + 0x520);
    const Arm& arm = g_arm[s];
    float u[12], f[12], h[12], ou[12], of[12], oh[12];
    memcpy(u, BoneMatrix(bones, arm.upper), sizeof(u));
    memcpy(f, BoneMatrix(bones, arm.fore), sizeof(f));
    memcpy(h, BoneMatrix(bones, arm.hand), sizeof(h));
    armik::Params prm;
    prm.pole[0] = -0.2f;  // cotovelo para baixo, um pouco para tras e para fora
    prm.pole[1] = -1.0f;
    prm.pole[2] = s ? 0.4f : -0.4f;
    if (g_folActor == actor) armik::RigidDir(g_fol, prm.pole, prm.pole);  // o polo gira com o tronco
    prm.twistShare = g_ikTwist;
    prm.scale = g_ikScale;
    bool reached = false;
    if (!armik::Solve(u, f, h, g_ikTarget[s] + 9, g_ikTarget[s], prm, ou, of, oh, &reached)) {
        InterlockedIncrement(&g_ikFailed);
        return false;
    }
    int n = 0;
    const int ids[3] = {arm.upper, arm.fore, arm.hand};
    for (int id : ids) {
        g_ikSaved[s][n].bone = id;
        memcpy(g_ikSaved[s][n++].m, BoneMatrix(bones, id), sizeof(float) * kMatrixFloats);
    }
    for (int k = 0; k < arm.childCount; ++k) {
        float* m = BoneMatrix(bones, arm.children[k]);
        g_ikSaved[s][n].bone = arm.children[k];
        memcpy(g_ikSaved[s][n++].m, m, sizeof(float) * kMatrixFloats);
        armik::Rebase(h, oh, m, m, g_ikScale);
    }
    g_ikSavedCount[s] = n;
    memcpy(BoneMatrix(bones, arm.upper), ou, sizeof(ou));
    memcpy(BoneMatrix(bones, arm.fore), of, sizeof(of));
    memcpy(BoneMatrix(bones, arm.hand), oh, sizeof(oh));
    memcpy(g_ikWritten[s], oh, sizeof(oh));
    g_ikActor = actor;
    g_ikHave[s] = true;
    if (!reached) InterlockedIncrement(&g_ikOutOfReach[s]);
    if (s == 1) {
        for (int i = 0; i < 3; ++i) g_ikLastTarget[i] = g_ikTarget[s][9 + i];
        float d[3];
        armik::Sub(g_ikTarget[s] + 9, u + 9, d);
        g_ikLastReach = armik::Len(d);
    }
    return true;
}

// Mao falsa sem headset ([Body] ArmIKTestCm): grip parado a frente da camera do jogo, cabo para a
// frente, 20 cm para o lado e 35 cm abaixo.
bool TestGrip(int s, headmath::Pose* grip) {
    float xf[12];
    if (g_ikTestCm <= 0 || !head::GameView(xf)) return false;
    headmath::YawQuat(headmath::YawOfRight(xf), grip->q);
    const float local[3] = {s ? 0.2f : -0.2f, -0.35f, -g_ikTestCm / 100};
    float off[3];
    headmath::Rotate(grip->q, local, off);
    for (int i = 0; i < 3; ++i) grip->p[i] = xf[9 + i] + off[i];
    return true;
}

// Comeco do RenderFrame: alvos das duas maos no espaco do modelo e IK.
void ArmsBegin(BYTE* actor) {
    g_ikHave[0] = g_ikHave[1] = false;
    if (!ResolveArms(actor)) return;
    float a[12];
    if (!ActorRows(actor, a)) return;  // nao e uma rotacao: nao arrisca
    bool any = false;
    for (int s = 0; s < 2; ++s) {
        headmath::Pose grip;
        if (!head::HandPose(s, &grip) && !TestGrip(s, &grip)) continue;
        float axes[9], pos[3];
        armik::HandFromGrip(grip, s == 0, g_ikPitch, g_ikWrist, axes, pos);
        armik::AxesToModel(a, axes, g_ikTarget[s]);
        armik::PointToModel(a, pos, g_ikTarget[s] + 9);
        if (ApplyArm(actor, s)) {
            InterlockedIncrement(&g_ikHands[s]);
            any = true;
        }
    }
    if (any) InterlockedIncrement(&g_ikFrames);
}

// Na visibilidade, depois do original: se o jogo refez os ossos desde o comeco do quadro, escreve de
// novo com o mesmo alvo.
void ArmsRedo(BYTE* actor) {
    if (actor != g_ikActor || *reinterpret_cast<BYTE* const*>(actor + 0x520) != g_armBones) return;
    BYTE* bones = *reinterpret_cast<BYTE**>(actor + 0x520);
    for (int s = 0; s < 2; ++s) {
        if (!g_ikHave[s]) continue;
        if (!memcmp(BoneMatrix(bones, g_arm[s].hand), g_ikWritten[s], sizeof(g_ikWritten[s]))) continue;
        if (ApplyArm(actor, s)) InterlockedIncrement(&g_ikRedone);
    }
}

void ArmsEnd() {
    BYTE* actor = g_ikActor;
    g_ikActor = nullptr;
    const bool have[2] = {g_ikHave[0], g_ikHave[1]};
    g_ikHave[0] = g_ikHave[1] = false;
    if (!actor) return;
    __try {
        BYTE* bones = *reinterpret_cast<BYTE**>(actor + 0x520);
        if (bones != g_armBones) return;  // o vetor mudou dentro do quadro: nao escreve
        for (int s = 0; s < 2; ++s)
            for (int k = 0; have[s] && k < g_ikSavedCount[s]; ++k)
                memcpy(BoneMatrix(bones, g_ikSaved[s][k].bone), g_ikSaved[s][k].m, sizeof(float) * kMatrixFloats);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// ---------------------------------------------------------------- desenho forcado
// Dentro de 0x4641E0, cada pedaco (subset) do LOD atual de uma parte visivel passa por um teste de
// frustum com o volume em subset+0x131C; so com ele o pedaco e marcado para desenho (subset+0x1215
// bit 0x2), e a parte (+0xC bit 0x2) e o ator (+0x148 bit 0x8) tambem. No corpo do Sherlock em 1a
// pessoa esse volume tem raio 0 na pelvis: olhando para a frente o teste falha e os bracos somem
// (quinta sessao Frida, docs/07-corpo-ik.md). Depois do original, o hook marca como desenhados os
// pedacos das partes visiveis, o mesmo que o jogo faz quando o teste passa.
const int kLodStride = 0x13C;
const int kSubsetStride = 0x1424;
volatile LONG g_forced;

void ForceDraw(BYTE* actor) {
    BYTE* parts = *reinterpret_cast<BYTE**>(actor + 0x6C0);
    const int count = *reinterpret_cast<const int*>(actor + 0x6C8);
    if (!parts || count <= 0 || count > kMaxParts) return;
    bool any = false;
    for (int i = 0; i < count; ++i) {
        BYTE* part = parts + i * kPartStride;
        DWORD* flags = reinterpret_cast<DWORD*>(part + 0xC);
        if (!(*flags & 0x1) || (*flags & 0x1000)) continue;  // nao visivel, ou o jogo pula o laco
        const int lod = *reinterpret_cast<const int*>(part + 0x3D4);
        if (lod < 0 || lod > 8) continue;
        const BYTE* lodBase = part + 0x10 + lod * kLodStride;
        BYTE* subsets = *reinterpret_cast<BYTE* const*>(lodBase);
        const int n = *reinterpret_cast<const int*>(lodBase + 8);
        if (!subsets || n <= 0 || n > 64) continue;
        for (int k = 0; k < n; ++k) {
            BYTE* f = subsets + k * kSubsetStride + 0x1215;
            if (!(*f & 0x1) || (*f & 0x2)) continue;
            *f |= 0x2;
            *flags |= 0x2;
            any = true;
            InterlockedIncrement(&g_forced);
        }
    }
    if (any) *reinterpret_cast<DWORD*>(actor + 0x148) |= 0x8;
}

const char* ActorName(BYTE* actor) {
    using NameFn = const char*(__thiscall*)(BYTE*);
    __try {
        NameFn fn = reinterpret_cast<NameFn>((*reinterpret_cast<void***>(actor))[3]);
        const char* s = fn(actor);
        return s ? s : "?";
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return "?";
    }
}

// Acha, pelo nome do elemento do modelo, o indice de cada parte de HideParts. Refaz quando o ator ou
// o modelo muda. Sem modelo carregado, tenta de novo na proxima chamada.
void Resolve(BYTE* actor) {
    const BYTE* model = *reinterpret_cast<BYTE* const*>(actor + 0x4BC);
    if (!model || !(*reinterpret_cast<const DWORD*>(model + 0x90) & 0x2)) return;
    const BYTE* obj = *reinterpret_cast<BYTE* const*>(model + 0xC);
    if (!obj || (actor == g_actor && obj == g_modelObj)) return;
    g_actor = actor;
    g_modelObj = obj;
    g_hideCount = 0;
    g_ready = false;
    const int parts = *reinterpret_cast<const int*>(actor + 0x6C8);
    const int elems = *reinterpret_cast<const int*>(obj + 0x48);
    const char* names = *reinterpret_cast<const char* const*>(obj + 0x40);
    char line[512];
    int len = snprintf(line, sizeof(line), "corpo: ator %p \"%s\" partes=%d elementos=%d;", actor,
                       ActorName(actor), parts, elems);
    if (parts != elems || parts <= 0 || parts > kMaxParts || !names) {
        Log("%s contagens nao conferem, nenhuma parte escondida", line);
        return;
    }
    bool first = g_hideNameCount == 0;
    for (int k = 0; k < g_hideNameCount; ++k) {
        int found = -1;
        for (int i = 0; i < elems && found < 0; ++i)
            if (!strncmp(names + i * kElementStride, g_hideNames[k], kNameLen)) found = i;
        if (found >= 0) g_hideIdx[g_hideCount++] = found;
        if (k == 0) first = found >= 0;
        if (len < static_cast<int>(sizeof(line)))
            len += snprintf(line + len, sizeof(line) - len, " %s=%d", g_hideNames[k], found);
    }
    g_ready = first;
    if (g_ready) {
        Log("%s", line);
        return;
    }
    // sem a cabeca o corpo fica escondido; os nomes ajudam a acertar HideParts
    Log("%s primeiro nome de HideParts nao achado: corpo continua escondido", line);
    len = snprintf(line, sizeof(line), "corpo: elementos:");
    for (int i = 0; i < elems && len < static_cast<int>(sizeof(line)); ++i)
        len += snprintf(line + len, sizeof(line) - len, " %.*s", kNameLen - 1, names + i * kElementStride);
    Log("%s", line);
}

DWORD __stdcall VisibilityDetour(BYTE* actor) {
    DWORD before = 0;
    bool cleared = false;
    BYTE* parts = nullptr;
    int hidden[kMaxHide];
    int hiddenCount = 0;
    __try {
        if ((*reinterpret_cast<const DWORD*>(actor + 0x148) & kMainCharacter) && *kCamMode == kModeGame) {
            InterlockedIncrement(&g_calls);
            before = *kCamFlags;
            if (before & kFirstPerson) Resolve(actor);
            if ((before & kFirstPerson) && actor == g_actor && g_ready) {
                *kCamFlags = before & ~kFirstPerson;
                cleared = true;
                parts = *reinterpret_cast<BYTE**>(actor + 0x6C0);
                const int count = *reinterpret_cast<const int*>(actor + 0x6C8);
                for (int k = 0; parts && k < g_hideCount; ++k) {
                    if (g_hideIdx[k] >= count) continue;
                    DWORD* f = reinterpret_cast<DWORD*>(parts + g_hideIdx[k] * kPartStride + 0xC);
                    if (!(*f & kShown)) continue;  // ja escondida pelo jogo: fica como esta
                    *f &= ~kShown;
                    hidden[hiddenCount++] = g_hideIdx[k];
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    const DWORD result = g_orig(actor);
    if (!cleared) return result;
    __try {
        const DWORD now = *kCamFlags;
        if (now == (before & ~kFirstPerson)) {
            *kCamFlags = before;
        } else {
            InterlockedIncrement(&g_flagsChanged);  // o jogo mexeu nas flags: elas ficam com ele
        }
        InterlockedIncrement(&g_shown);
        for (int k = 0; k < hiddenCount; ++k)
            *reinterpret_cast<DWORD*>(parts + hidden[k] * kPartStride + 0xC) |= kShown;
        if (hiddenCount) InterlockedExchangeAdd(&g_partsHidden, hiddenCount);
        if (*reinterpret_cast<const DWORD*>(actor + 0x148) & 0x4) {  // vai ser desenhado
            ForceDraw(actor);
            g_seenFrame = g_frame;
            FollowRedo(actor);
            CollapseBones(actor);
            if (g_armIK) ArmsRedo(actor);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return result;
}

char g_iniPath[MAX_PATH];
FILETIME g_iniTime{};

// Ajustes da IK, lidos ao abrir e de novo quando o shvr.ini muda (BeginFrame, thread do jogo).
// Valores com sinal ou fracao: lidos como texto.
void LoadArmTuning() {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (GetFileAttributesExA(g_iniPath, GetFileExInfoStandard, &a)) g_iniTime = a.ftLastWriteTime;
    char text[64];
    GetPrivateProfileStringA("Body", "HandPitchDeg", "45", text, sizeof(text), g_iniPath);
    const float pitchDeg = static_cast<float>(atof(text));
    g_ikPitch = pitchDeg * kDegToRad;
    GetPrivateProfileStringA("Body", "WristOffsetCm", "-6,0,3", text, sizeof(text), g_iniPath);
    float w[3] = {-6, 0, 3};
    if (sscanf_s(text, "%f , %f , %f", &w[0], &w[1], &w[2]) != 3) {
        w[0] = -6, w[1] = 0, w[2] = 3;
        Log("corpo: WristOffsetCm ilegivel, usando -6,0,3");
    }
    for (int i = 0; i < 3; ++i) g_ikWrist[i] = w[i] / 100;
    GetPrivateProfileStringA("Body", "ForearmTwist", "0.5", text, sizeof(text), g_iniPath);
    g_ikTwist = static_cast<float>(atof(text));
    GetPrivateProfileStringA("Body", "ArmIKTestCm", "0", text, sizeof(text), g_iniPath);
    g_ikTestCm = static_cast<float>(atof(text));
    GetPrivateProfileStringA("Body", "ArmScale", "1.15", text, sizeof(text), g_iniPath);
    g_ikScale = static_cast<float>(atof(text));
    if (!(g_ikScale >= 0.5f && g_ikScale <= 2)) {
        Log("corpo: ArmScale fora de 0,5..2, usando 1");
        g_ikScale = 1;
    }
    g_follow = GetPrivateProfileIntA("Body", "Follow", 1, g_iniPath) != 0;
    g_followHeight = GetPrivateProfileIntA("Body", "FollowHeight", 1, g_iniPath) != 0;
    GetPrivateProfileStringA("Body", "FollowYawDeg", "30", text, sizeof(text), g_iniPath);
    const float deadDeg = static_cast<float>(atof(text));
    g_followDead = deadDeg < 0 ? -1 : deadDeg * kDegToRad;
    GetPrivateProfileStringA("Body", "NeckCm", "0,-10,8", text, sizeof(text), g_iniPath);
    float nk[3] = {0, -10, 8};
    if (sscanf_s(text, "%f , %f , %f", &nk[0], &nk[1], &nk[2]) != 3) {
        nk[0] = 0, nk[1] = -10, nk[2] = 8;
        Log("corpo: NeckCm ilegivel, usando 0,-10,8");
    }
    for (int i = 0; i < 3; ++i) g_neck[i] = nk[i] / 100;
    // o shvr.ini tambem muda pelo CountsPerDeg da calibracao do giro: so loga o que mudou aqui
    static float last[13] = {1e9f};
    const float now[13] = {pitchDeg, w[0],  w[1],  w[2],  g_ikTwist, g_ikTestCm, g_ikScale,
                           g_follow ? 1.0f : 0.0f, g_followHeight ? 1.0f : 0.0f, deadDeg, nk[0], nk[1], nk[2]};
    if (!memcmp(last, now, sizeof(now))) return;
    memcpy(last, now, sizeof(now));
    Log("corpo: IK HandPitchDeg=%.0f WristOffsetCm=%.1f,%.1f,%.1f ForearmTwist=%.2f ArmIKTestCm=%.0f ArmScale=%.2f",
        pitchDeg, w[0], w[1], w[2], g_ikTwist, g_ikTestCm, g_ikScale);
    Log("corpo: segue a cabeca Follow=%d FollowHeight=%d FollowYawDeg=%.0f NeckCm=%.1f,%.1f,%.1f", g_follow,
        g_followHeight, deadDeg, nk[0], nk[1], nk[2]);
}

}  // namespace

void Load(HMODULE self) {
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(self, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    char* dot = strrchr(path, '.');
    if (!dot || dot + 5 > path + MAX_PATH) return;
    strcpy_s(dot, path + MAX_PATH - dot, ".ini");
    g_show = GetPrivateProfileIntA("Body", "Show", 0, path) != 0;
    char list[kMaxHide * kNameLen];
    GetPrivateProfileStringA("Body", "HideParts", "chr_sherlock_head", list, sizeof(list), path);
    g_hideNameCount = 0;
    char* next = nullptr;
    for (char* t = strtok_s(list, ", ", &next); t && g_hideNameCount < kMaxHide;
         t = strtok_s(nullptr, ", ", &next)) {
        strncpy_s(g_hideNames[g_hideNameCount], t, _TRUNCATE);
        _strlwr_s(g_hideNames[g_hideNameCount]);  // o jogo guarda e compara os nomes em minusculas
        ++g_hideNameCount;
    }
    g_armsOnly = GetPrivateProfileIntA("Body", "ArmsOnly", 1, path) != 0;
    g_keepClavicles = GetPrivateProfileIntA("Body", "KeepClavicles", 1, path) != 0;
    g_armIK = GetPrivateProfileIntA("Body", "ArmIK", 0, path) != 0;
    Log("corpo: Show=%d HideParts=%d nomes ArmsOnly=%d KeepClavicles=%d ArmIK=%d", g_show, g_hideNameCount,
        g_armsOnly, g_keepClavicles, g_armIK);
    strcpy_s(g_iniPath, path);
    LoadArmTuning();
}

void BeginFrame() {
    if (g_show) {  // ajustes da IK e do seguir sem reabrir o jogo: rele quando o shvr.ini muda
        static ULONGLONG checked = 0;
        const ULONGLONG now = GetTickCount64();
        if (now - checked >= 1000) {
            checked = now;
            WIN32_FILE_ATTRIBUTE_DATA a;
            if (GetFileAttributesExA(g_iniPath, GetFileExInfoStandard, &a) &&
                CompareFileTime(&a.ftLastWriteTime, &g_iniTime) != 0)
                LoadArmTuning();
        }
    }
    // O ator do quadro anterior, se a visibilidade mostrou o corpo nele. Colapsar e resolver a IK antes
    // da 1a passada nao depende da ordem visibilidade/skinning dentro de cada passada.
    if (!g_show || (!g_armsOnly && !g_armIK && !g_follow) || !g_ready || g_seenFrame != g_frame - 1) return;
    BYTE* actor = const_cast<BYTE*>(g_actor);
    if (!actor || *kCamMode != kModeGame || !(*kCamFlags & kFirstPerson)) return;
    __try {
        if (!(*reinterpret_cast<const DWORD*>(actor + 0x148) & kMainCharacter)) return;
        FollowBegin(actor);  // primeiro: colapso e IK guardam e usam os ossos ja movidos
        // ator trocado: o vetor de ossos nao e o resolvido
        if (g_armsOnly && *reinterpret_cast<BYTE* const*>(actor + 0x520) == g_bonesArray) CollapseBones(actor);
        if (g_armIK) ArmsBegin(actor);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Na ordem inversa da escrita: IK, colapso e, por ultimo, o seguir a cabeca.
void EndFrame() {
    ++g_frame;
    ArmsEnd();
    BYTE* actor = g_collapsedActor;
    g_collapsedActor = nullptr;
    if (actor) {
        __try {
            BYTE* bones = *reinterpret_cast<BYTE**>(actor + 0x520);
            if (bones == g_bonesArray)  // se o vetor mudou dentro do quadro, nao escreve
                for (int k = 0; k < g_collapseCount; ++k)
                    if (g_savedValid[k])
                        memcpy(bones + g_collapse[k] * kBoneStride + 0x154, g_saved[k], sizeof(g_saved[k]));
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        memset(g_savedValid, 0, sizeof(g_savedValid));
    }
    FollowEnd();
}

void Install() {
    if (!g_show) return;
    void* target = reinterpret_cast<void*>(kVisibility);
    if (memcmp(target, kPrologue, sizeof(kPrologue)) != 0) {
        Log("corpo: prologo de 0x4641E0 nao confere; corpo em 1a pessoa desligado");
        return;
    }
    Hook("Visibility", target, reinterpret_cast<void*>(VisibilityDetour),
         reinterpret_cast<void**>(&g_orig));
}

void LogSecond() {
    const LONG calls = InterlockedExchange(&g_calls, 0);
    const LONG shown = InterlockedExchange(&g_shown, 0);
    const LONG hidden = InterlockedExchange(&g_partsHidden, 0);
    const LONG changed = InterlockedExchange(&g_flagsChanged, 0);
    const LONG collapsed = InterlockedExchange(&g_collapsedBones, 0);
    const LONG forced = InterlockedExchange(&g_forced, 0);
    if (calls || changed)
        Log("corpo: chamadas=%ld mostrado=%ld partes-escondidas=%ld flags-mudaram=%ld ossos-colapsados=%ld "
            "pedacos-forcados=%ld",
            calls, shown, hidden, changed, collapsed, forced);
    const LONG folFrames = InterlockedExchange(&g_folFrames, 0), folRedone = InterlockedExchange(&g_folRedone, 0);
    // deslocamento do corpo no espaco do modelo (frente, cima, direita), em cm; giro do tronco e da
    // cabeca em relacao ao yaw do jogo
    if (folFrames)
        Log("seguir: quadros=%ld refeitos=%ld corpo (%.0f %.0f %.0f) cm, tronco %.0f graus, cabeca %.0f graus",
            folFrames, folRedone, g_folLastT[0] * 100, g_folLastT[1] * 100, g_folLastT[2] * 100,
            g_folLastYaw * kRadToDeg, g_folLastHead * kRadToDeg);
    const LONG frames = InterlockedExchange(&g_ikFrames, 0);
    const LONG hl = InterlockedExchange(&g_ikHands[0], 0), hr = InterlockedExchange(&g_ikHands[1], 0);
    const LONG ol = InterlockedExchange(&g_ikOutOfReach[0], 0), orr = InterlockedExchange(&g_ikOutOfReach[1], 0);
    const LONG redone = InterlockedExchange(&g_ikRedone, 0), failed = InterlockedExchange(&g_ikFailed, 0);
    // alvo da mao direita no espaco do modelo (frente, cima, direita) e distancia ao ombro (alcance 0,495)
    if (frames || failed)
        Log("ik: quadros=%ld maos=%ld/%ld fora-do-alcance=%ld/%ld refeitos=%ld falhas=%ld; mao direita "
            "(%.2f %.2f %.2f) a %.2f m do ombro",
            frames, hl, hr, ol, orr, redone, failed, g_ikLastTarget[0], g_ikLastTarget[1], g_ikLastTarget[2],
            g_ikLastReach);
}

}  // namespace body
