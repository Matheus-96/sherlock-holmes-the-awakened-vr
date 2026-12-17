// Tela de cinema (#20, #21): jogo em D3D9On12 e backbuffer entregue ao OpenXR (D3D12) num painel.
#pragma once
#include <windows.h>
#include <d3d9.h>
#include "headmath.h"

namespace xr {
// "local" no espaco LOCAL do OpenXR (vai na camada), "rel" relativa ao recentrar (camera).
struct Eye {
    headmath::Pose local, rel;
    float tan[4] = {};  // tangentes do FOV: esquerda, direita, cima, baixo (sinais do XrFovf)
};
struct Hand {
    headmath::Pose rel;  // grip do controle, relativo ao recentrar (como a cabeca)
    bool valid = false;
};
struct Head {
    headmath::Pose local, rel;
    Eye eye[2];
    bool eyes = false;  // o runtime devolveu os dois olhos
    Hand hand[2];       // 0 = esquerda, 1 = direita
};
// Botoes dos controles Touch (#39), pelo lado fisico. Gatilho e grip ja com histerese.
enum Button { kGripL, kGripR, kTriggerL, kTriggerR, kX, kY, kA, kB, kMenu, kStickL, kStickR, kButtons };
struct Controls {
    bool down[kButtons] = {};
    unsigned presses[kButtons] = {};  // contador de apertos: toque curto entre duas leituras nao se perde
    float stick[2][2] = {};           // [mao][x,y], -1..1
    float grip[2] = {}, trigger[2] = {};
    // #40: raio do controle (pose aim) no painel, so quando o painel esta na tela. uv 0..1 da esquerda e
    // de cima da imagem do jogo.
    bool pointer[2] = {};
    float pointerUv[2][2] = {};
};
// O que a imagem de um quadro e; viaja com a textura ate o xrEndFrame.
struct FrameTag {
    bool head = false;    // desenhada com a cabeca: camada de projecao; senao, painel
    bool stereo = false;  // olho esquerdo na metade esquerda da textura, direito na direita
    Eye eye[2];           // pose e FOV usados no desenho de cada olho (mono: iguais)
};
void Load(HMODULE self);               // le shvr.ini (ao lado do .asi); nao inicializa nada
IDirect3D9* Create9(UINT sdk);         // IDirect3D9 sobre 9On12, ou nullptr = usar o D3D9 comum
void OnPresent(IDirect3DDevice9* dev, const FrameTag& tag);  // antes do Present real
bool GetHead(Head* out);
bool GetControls(Controls* out);       // ultimo estado dos controles; false = sem sessao/controles               // ultima pose publicada pela thread XR, sem bloquear no OpenXR
bool CaptureLeft(IDirect3DDevice9* dev);  // entre as passadas: backbuffer -> olho esquerdo
void RequestDump();                    // [XR] DumpEyes=1: grava os dois olhos do proximo quadro em BMP
void ReleaseDevice();                  // solta o que prende o device D3D9 (antes de CreateDevice/Reset)
void Shutdown();                       // encerra a sessao e a instancia OpenXR
// Legenda do gameplay (#40) numa camada propria, solta no mundo (estilo do coc-vr): so aparece sobre a
// vista pela cabeca. nullptr ou vazio = esconder. Qualquer thread.
void SetSubtitle(const wchar_t* text);
bool SubtitleOk();                     // [Subtitles] Enable=1 e a camada nao falhou
}  // namespace xr
