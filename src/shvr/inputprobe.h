// Sonda de entrada (#39): so log. Descobre por onde cada tela do jogo le teclado, mouse e cursor.
#pragma once

namespace inputprobe {
void Install(void* ownModule);  // hooks do DirectInput e das APIs Win32 de entrada
void LogSecond();               // uma linha "in:" por segundo, so quando houve atividade
}  // namespace inputprobe
