// Corpo do Sherlock em 1a pessoa (#41, docs/07-corpo-ik.md). Hook opcional em 0x4641E0 (visibilidade
// do ator), instalado so com [Body] Show=1.
#pragma once
#include <windows.h>

namespace body {
void Load(HMODULE self);  // [Body] do shvr.ini
void Install();           // depois do SHA-1; confere o prologo e so hooka com Show=1
// Comeco do RenderFrame, antes da 1a passada: colapsa os ossos do ator visto no quadro anterior.
void BeginFrame();
// Fim do RenderFrame (todas as passadas): devolve as matrizes dos ossos colapsados ([Body] ArmsOnly).
void EndFrame();
void LogSecond();
}  // namespace body
