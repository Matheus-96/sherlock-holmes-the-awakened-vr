// Tela de cinema (#20, #21): jogo em D3D9On12 e backbuffer entregue ao OpenXR (D3D12) num painel.
#pragma once
#include <windows.h>
#include <d3d9.h>
#include "headmath.h"

namespace xr {
// Cabeca: "local" no espaco LOCAL do OpenXR (vai na camada), "rel" relativa ao recentrar (camera).
struct Head {
    headmath::Pose local, rel;
};
// O que a imagem de um quadro e; viaja com a textura ate o xrEndFrame.
struct FrameTag {
    bool head = false;       // desenhada com a cabeca: camada de projecao; senao, painel
    headmath::Pose pose;     // pose usada no desenho (LOCAL)
    float tanH = 0, tanV = 0;  // meia tangente do FOV do jogo
};
void Load(HMODULE self);               // le shvr.ini (ao lado do .asi); nao inicializa nada
IDirect3D9* Create9(UINT sdk);         // IDirect3D9 sobre 9On12, ou nullptr = usar o D3D9 comum
void OnPresent(IDirect3DDevice9* dev, const FrameTag& tag);  // antes do Present real
bool GetHead(Head* out);               // ultima pose publicada pela thread XR, sem bloquear no OpenXR
void ReleaseDevice();                  // solta o que prende o device D3D9 (antes de CreateDevice/Reset)
void Shutdown();                       // encerra a sessao e a instancia OpenXR
}  // namespace xr
