// Sonda do caminho de render (#38): so log. Tudo aqui roda na thread do jogo, menos Request().
#pragma once
#include <windows.h>
#include <d3d9.h>

namespace probe {
void Load(HMODULE self);                       // [Debug] do shvr.ini
void Request();                                // F11: traca os proximos quadros
void HookDevice(IDirect3DDevice9* dev);        // hooks de desenho e alvo de render
void Event(const char* name, DWORD eax, DWORD ret);  // funcao do jogo chamada
void CamSet(const BYTE* cam, DWORD ret);
void VsConstants(UINT reg, const float* v, UINT count);
void Transform(D3DTRANSFORMSTATETYPE t, const D3DMATRIX* m);
void FlushPart(const char* name, DWORD arg);  // #40: partes do RenderFlush (camada 2D)
void OnPresent();                              // fim do quadro
}  // namespace probe
