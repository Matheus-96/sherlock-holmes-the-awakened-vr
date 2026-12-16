// Tela de cinema (#20, #21): jogo em D3D9On12 e backbuffer entregue ao OpenXR (D3D12) num painel.
#pragma once
#include <windows.h>
#include <d3d9.h>

namespace xr {
void Load(HMODULE self);               // le shvr.ini (ao lado do .asi); nao inicializa nada
IDirect3D9* Create9(UINT sdk);         // IDirect3D9 sobre 9On12, ou nullptr = usar o D3D9 comum
void OnPresent(IDirect3DDevice9* dev); // antes do Present real
void ReleaseDevice();                  // solta o que prende o device D3D9 (antes de CreateDevice/Reset)
void Shutdown();                       // encerra a sessao e a instancia OpenXR
}  // namespace xr
