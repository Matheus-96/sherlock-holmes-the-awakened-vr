// Vista pela cabeca (#38): decide por quadro se a camera segue o headset, troca o transform que o
// CamSet recebe e desenha o quadro uma vez por olho. Tudo aqui roda na thread do jogo, menos
// LogSecond().
#pragma once
#include <windows.h>
#include <d3d9.h>
#include "xr.h"

namespace head {
// Chamadas ao jogo, com as convencoes dele resolvidas em shvr.cpp.
struct Engine {
    bool (*renderFrame)(void* core);
    void (*camSet)(void* cam, const float* xf, const double* time);
};

void Load(HMODULE self);  // [Head] do shvr.ini
// Devolve o transform que o CamSet deve ler: o do jogo ou o composto com a cabeca. "time" e o
// argumento de pilha do CamSet.
const float* CamSet(BYTE* cam, const float* xf, DWORD ret, const double* time);
// Substitui o RenderFrame do jogo: uma passada, ou uma por olho.
bool RenderFrame(const Engine& game, void* core);
// Depois de calculada a direcao do passo (path 0 = 0x5866A0, 1 = 0x584AB0): soma o yaw da cabeca.
void WalkDirection(float* dir, int path);
// Dentro de 0x4F30E0: alarga o FOV e troca o aspecto enquanto a vista segue a cabeca.
void BeforeFov(const BYTE* cam, float* fovDeg);
void AfterFov();
void AfterProjection(BYTE* cam);    // saida de 0x4F3440: a projecao do olho em desenho
void RenderWorld();                 // o mundo vai ser desenhado nesta passada
xr::FrameTag EndFrame();            // no Present: o que a imagem deste quadro e
void LogSecond();
// Transform do jogo, sem a cabeca, do ultimo quadro em 1a pessoa (direita, cima, tras, posicao; 1 u =
// 1 m). false = fora do gameplay em 1a pessoa. So na thread do jogo.
bool GameView(float xf[12]);
// Grip de um controle (0 = esquerda, 1 = direita) no mundo do jogo, no quadro em desenho: o mesmo
// instantaneo da cabeca que os olhos usam e o yaw do jogo, como em Compose. false = a vista nao segue a
// cabeca neste quadro ou o controle nao tem pose. So na thread do jogo, entre o CamSet e o Present.
bool HandPose(int side, headmath::Pose* world);
// Cabeca relativa ao recentrar e transform do jogo sem ela, os mesmos que a camera compoe no quadro
// em desenho: o corpo segue a cabeca por eles (#41). Mesmas condicoes de HandPose.
bool HeadPose(headmath::Pose* rel, float game[12]);
// Olho em desenho na vista estereo (#40): tangentes do FOV e posicao no espaco da cabeca (direita, cima,
// tras; metros). false = fora das passadas por olho. So na thread do jogo.
bool DrawingEye(float tan[4], float off[3]);
// O quadro em desenho vai para a vista pela cabeca (estereo ou mono), nao para o painel. [hipotese] So
// durante o RenderFrame; o quadro pode ainda cair no painel se a passada falhar.
bool DrawingHeadView();
// Ponto do mundo do jogo visto pelo olho em desenho, como tangentes (direita, cima). false = fora das
// passadas por olho ou o ponto esta atras do olho.
bool EyeTangents(const float world[3], float t[2]);
}  // namespace head
