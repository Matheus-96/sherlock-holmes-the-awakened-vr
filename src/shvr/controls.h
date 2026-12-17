// Controles Touch (#39): teclado e mouse virtuais no GetDeviceData do jogo, mapeados pelas acoes do
// setup.ini, e a escolha do objeto de interacao pela proximidade da mao. Tudo roda na thread do jogo.
#pragma once
#include <windows.h>

namespace controls {
void Load(HMODULE self);  // [Controls] [Buttons] [Hands] do shvr.ini
void Init();              // depois do SHA-1: tabelas de teclas do jogo + [keys] do setup.ini
// No GetDeviceData do jogo, depois do original. kind 1 = teclado, 2 = mouse. Acrescenta eventos ao
// buffer (ate "capacity") e pode trocar o resultado; *count e o total de eventos no buffer.
void Inject(int kind, void* rgdod, DWORD cbData, DWORD* count, DWORD capacity, HRESULT* hr);
// No lugar de 0x4F4440 (camera em ECX; objeto e zona na pilha). true = a mao decidiu: o original
// nao roda.
bool PickZone(BYTE* cam, BYTE* obj, int zone);
void OnPresent();  // fim do quadro: logs "mao:" e "mao-pick:"
// #40: ponto da zona escolhida pela mao no mundo do jogo (o mesmo de [Hands] Point), do quadro atual ou
// do anterior. false = a mao nao escolheu nada.
bool ActionPoint(float out[3]);
}  // namespace controls
