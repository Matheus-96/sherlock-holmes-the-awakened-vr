# 08 — Telas, HUD e legendas (#40)

Confiança: **observado** / **[hipótese]** / [relato] (dito pelo usuário).

## Sonda da camada 2D (2026-12-16, no monitor, sem headset)

`F11` com o traço estendido (`probe.cpp`): dentro do RenderFlush, cada desenho com FVF, shader, textura, matrizes e o primeiro vértice. Seis traços: gameplay sem ícone, com ícone de ação, com legenda, conversa, inventário e documentos.

### Observado

- RenderFlush (`0x447F30`) chama `0x4D4A30(ctx, 1)`, a fila (`0x4C7500`) e `0x4D4A30(ctx, 0)`.
  - `0x4D4A30` é stdcall (`ret 8`), sem registradores de entrada. O segundo argumento escolhe os elementos pelo bit 5 de `+0x11C`.
- Todos os desenhos 2D: `DrawPrimitive`, lista de triângulos, **FVF `0x252`** (XYZ, normal, cor, 2 coordenadas de textura; stride 44), sem vertex shader, z = 0. **Não são vértices já transformados (XYZRHW).**
  - `VIEW` = mapeia a tela virtual 1024x768 para o NDC (`2/1024`, `-2/768`, translação `-1, 1`).
  - `PROJECTION` = identidade com o meio texel (`-0,5/1024`, `+0,5/768`).
  - Os dois são passados uma vez, antes do primeiro desenho 2D do quadro.
- Grupo 1 em gameplay: dois quadrados em tela cheia com texturas do tamanho do alvo (1280x1024 e 640x512). [hipótese] Composição do pós-processo (brilho). Tem de continuar em tela cheia em cada olho.
- Grupo 0 em gameplay:
  - ícone de ação: textura 64x64 com o primeiro vértice em (511, 482);
  - legenda: faixa 512x32 em y = 640 e texto com a fonte 1024x512, em y = 650.
- Menus (inventário, documentos): só grupo 0, com fundo em tela cheia (1024x638, 1024x768) e botões 185x75. Esses vão para o painel e ficam como estão.

## Camada 2D por olho (implementação, NÃO testada no headset)

- Hook em `0x4D4A30`. Só no grupo 0 e só nas passadas por olho do estéreo (`head::DrawingEye`), a projeção do jogo recebe um ajuste em NDC: `ndc' = s * ndc + c`.
- `s` e `c` (`headmath::HudPlane`) põem a tela virtual num plano perpendicular ao olhar, parado à frente da cabeça. O FOV assimétrico e o deslocamento de cada olho entram na conta. Teste em `tools/headtest`.
- A projeção do jogo volta ao device no fim do grupo. Painel, mono e grupo 1 não mudam.
- Chaves em `[Hud]`: `Overlay=1` (0 = como o jogo), `DistCm=150`, `WidthDeg=60` (a tela 4:3 do jogo, vista da cabeça).
- Log por segundo: `hud: camada por olho=N` (2 por quadro no estéreo) e `sem-projecao` (grupo 0 sem projeção conhecida: fica como o jogo).
