// Corpo do Sherlock em 1a pessoa (#41). Enderecos validos so para o game.exe de SHA-1 68cd30df...
//
// 0x4641E0 (visibilidade do ator) sai cedo, sem marcar o ator como visivel, para o personagem
// principal quando DAT_007DA1AC tem o bit 0x20 (camera de 1a pessoa). Durante a chamada para ele,
// no modo Game, o hook apaga esse bit; a visibilidade e o skinning normais fazem o resto. Na mesma
// janela apaga o bit 0x4 ("mostrada", o mesmo de element_hide) das partes de [Body] HideParts, que
// assim nao sao desenhadas. Os bits voltam na saida. docs/07-corpo-ik.md, "Segunda sessao Frida".
#include "body.h"

#include <cstdio>
#include <cstring>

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

BYTE* g_collapsedActor = nullptr;  // matrizes colapsadas neste RenderFrame, a devolver
float g_saved[kMaxBones][kMatrixFloats];
LONG g_frame = 0, g_collapsedFrame = -1;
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

// Dentro da visibilidade, com o corpo mostrado: a primeira passada do RenderFrame guarda e colapsa;
// as seguintes (o outro olho) encontram tudo ja colapsado.
void CollapseBones(BYTE* actor) {
    if (!g_armsOnly) return;
    if (g_collapsedActor && g_collapsedFrame == g_frame) return;
    g_collapsedActor = nullptr;  // de um RenderFrame sem EndFrame: o jogo ja refez as matrizes
    if (!ResolveBones(actor)) return;
    BYTE* bones = *reinterpret_cast<BYTE**>(actor + 0x520);
    for (int k = 0; k < g_collapseCount; ++k) {
        float* m = reinterpret_cast<float*>(bones + g_collapse[k] * kBoneStride + 0x154);
        memcpy(g_saved[k], m, sizeof(g_saved[k]));
        memset(m, 0, 9 * sizeof(float));  // base 3x3; a posicao (m[9..11]) fica
    }
    g_collapsedActor = actor;
    g_collapsedFrame = g_frame;
    InterlockedExchangeAdd(&g_collapsedBones, g_collapseCount);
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
        if (*reinterpret_cast<const DWORD*>(actor + 0x148) & 0x4) CollapseBones(actor);  // vai ser desenhado
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return result;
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
    Log("corpo: Show=%d HideParts=%d nomes ArmsOnly=%d KeepClavicles=%d", g_show, g_hideNameCount,
        g_armsOnly, g_keepClavicles);
}

void EndFrame() {
    ++g_frame;
    BYTE* actor = g_collapsedActor;
    if (!actor) return;
    g_collapsedActor = nullptr;
    __try {
        BYTE* bones = *reinterpret_cast<BYTE**>(actor + 0x520);
        if (bones != g_bonesArray) return;  // o vetor mudou dentro do quadro: nao escreve
        for (int k = 0; k < g_collapseCount; ++k)
            memcpy(bones + g_collapse[k] * kBoneStride + 0x154, g_saved[k], sizeof(g_saved[k]));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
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
    if (calls || changed)
        Log("corpo: chamadas=%ld mostrado=%ld partes-escondidas=%ld flags-mudaram=%ld ossos-colapsados=%ld",
            calls, shown, hidden, changed, collapsed);
}

}  // namespace body
