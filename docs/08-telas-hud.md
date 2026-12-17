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
- As três chaves valem com o jogo aberto: o mod relê o `shvr.ini` quando ele muda.
- Outros chamadores de `0x4D4A30`: `0x447540` (quadro só de interface: BeginScene, grupo 0, EndAndPresent) e `0x4ACE40` (de `0x403B90`). Os dois rodam fora das passadas por olho, então ficam como o jogo.
- Valores esperados com o padrão, o FOV medido e 63 mm entre os olhos: o centro da camada fica cerca de 57 px à direita do centro do olho esquerdo e 57 px à esquerda no direito (olho com 1280 px), e cerca de 18 px acima nos dois. O log mostra `c` ≈ ±0,089 e 0,035.

### Roteiro no headset

`F11` com o ícone de ação na tela: o traço marca `hud=1` nos desenhos do grupo 0 em cada passada.

1. Olhar para um item até aparecer o ícone de ação (a mão). Ele fica nítido, sem duplicar? Parece a que distância?
2. Pôr a mão do Sherlock embaixo do ícone: incomoda ver o ícone por cima da mão?
3. Andar até uma legenda aparecer: dá para ler? O tamanho está bom?
4. Passar por uma porta ou mudar de área: algum escurecimento ou tela cheia fica encolhido num retângulo?
5. Comparar: trocar `Overlay=1` por `0` no `shvr.ini` da pasta do jogo, salvar e olhar o ícone de novo (vale sem reabrir). Voltar a `1`.
6. Se o tamanho ou a distância incomodarem, mudar `WidthDeg` (padrão 60) ou `DistCm` (padrão 150) e salvar.

## Legenda e ícone de ação: leitura estática (2026-12-16)

- Legenda do gameplay: Lua `quest_dialog_onPhraseStart` (bloco 3954) busca o texto no locale e chama `image:setText(txt, font_size, font)` no elemento `quest_dialog_textimage`. O fundo é `quest_dialog_bg`. `quest_dialog_onPhraseEnd` esconde os dois (`visible = false`). A opção do jogo vem de `setup:subtitles()`. observado
- `setText` com variável é `0x4CE440`: thiscall (elemento em ECX), argumentos (variável, tamanho, fonte), `ret 0xC`. A variável tem o tipo em `+0x48` (3 = texto largo) e o valor em `+0x40`. observado
- Elemento 2D (stillframe): nome em `+1`, visível em `+0x44A`, x/y em `+0x410`/`+0x414`, largura/altura em `+0x420`/`+0x428`, grupo no bit 5 de `+0x11C`. observado (`0x4D1130`, `0x4D4A30`, `0x4CE440`)
- `0x4D1130` só enfileira o elemento; o desenho sai na fila do fim de `0x4D4A30`. Mudar x/y de um elemento durante o grupo 0 de cada passada muda só aquele olho. [hipótese]
- A mira é o elemento `aim_sf`, centrado (`game_aim_initialize`, bloco 3861). O ícone de ação (64x64, primeiro vértice em 511, 482) ainda não tem dono: a sonda abaixo lista os elementos visíveis.

### Sonda (no `F11`, junto com o teste da camada)

- `tr:   2d elemento`: cada elemento visível do grupo, com nome, posição e tamanho.
- `texto:` (sempre, até 2000 linhas): cada `setText` com o nome do elemento e o texto.
