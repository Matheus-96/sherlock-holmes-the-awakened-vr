// Entrada (#39): sonda (log) e hooks do DirectInput onde os controles Touch sao injetados.
#pragma once

namespace inputprobe {
void Install(void* ownModule);  // hooks do DirectInput e das APIs Win32 de entrada
void LogSecond();               // uma linha "in:" por segundo, so quando houve atividade
}  // namespace inputprobe
