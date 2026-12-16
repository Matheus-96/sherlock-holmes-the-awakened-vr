// Vista pela cabeca (#38): decide por quadro se a camera segue o headset e troca o transform que o
// CamSet recebe. Tudo aqui roda na thread do jogo, menos LogSecond().
#pragma once
#include <windows.h>
#include "xr.h"

namespace head {
void Load(HMODULE self);  // [Head] do shvr.ini
// Devolve o transform que o CamSet deve ler: o do jogo ou o composto com a cabeca.
const float* CamSet(const BYTE* cam, const float* xf, DWORD ret);
void RenderWorld(const BYTE* cam);  // o mundo vai ser desenhado com esta camera
xr::FrameTag EndFrame();            // no Present: o que a imagem deste quadro e
void LogSecond();
}  // namespace head
