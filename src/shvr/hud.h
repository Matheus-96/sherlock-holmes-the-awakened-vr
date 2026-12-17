// Camada 2D do gameplay (#40): mira, icone de acao e legendas do grupo 0 da interface (0x4D4A30) vao, em
// cada olho, para um plano parado a frente da cabeca. Antes eram desenhados no mesmo pixel nos dois olhos
// e divergiam (FOV assimetrico). Roda na thread do jogo.
#pragma once
#include <windows.h>
#include <d3d9.h>

namespace hud {
using SetTransformFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DTRANSFORMSTATETYPE, const D3DMATRIX*);

// [Hud] do shvr.ini. "original" aponta para o SetTransform sem o hook (preenchido quando o device nasce).
void Load(HMODULE self, const SetTransformFn* original);
// No SetTransform do jogo: devolve a matriz a passar adiante (a ajustada ao olho dentro da camada).
const D3DMATRIX* OnSetTransform(IDirect3DDevice9* dev, D3DTRANSFORMSTATETYPE t, const D3DMATRIX* m);
// Em volta do grupo 0 da interface.
void BeginOverlay();
void EndOverlay();
bool Active();  // a projecao do olho esta no device agora
void LogSecond();
}  // namespace hud
