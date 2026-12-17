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

## Camada 2D por olho (testada no headset em 2026-12-16)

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

## Sessão no headset (2026-12-16, 21:39–21:42)

- A camada por olho rodou: `hud: camada por olho=144/s`, `s 0.537 0.376 c -0.089 0.035`, como esperado. Os desenhos do grupo 0 saem com `hud=1`. observado
- Elementos visíveis no grupo 0: `cur_mode_ico` (1000, 744, 24x24), `quest_action` (o ícone da mão; 536, 372, 45x45, mexe um pouco), `aim_sf` (480.5, 371, 63x26). Com legenda: `quest_dialog_textimage` (0, 650, 1024x23.8) e `quest_dialog_bg` (0, 640, 1024x43.8). O grupo 1 é o pós-processo (bloom, DOF) em tela cheia. observado
- O `setText` da legenda traz o texto inteiro, sem o nome de quem fala: `texto: "quest_dialog_textimage" tipo=3 "Where are my matches?"`. observado
- Avaliação do usuário: a mão poderia ser mais visível e mais estável em cima do item. A legenda funcionou, mas ficou ruim de ler. Pediu a legenda solta no mundo, acompanhando os movimentos, como no coc-vr.

## Legenda solta no mundo e ícone no item (implementação, NÃO testada no headset)

### Legenda (estilo do coc-vr, rodada 15 de lá)

- O texto vem do `setText` em `quest_dialog_textimage`. A legenda aparece enquanto esse elemento estiver visível (`+0x44A`), ou seja, o jogo ainda decide quando mostrar e quando esconder. Com a legenda desligada nas opções do jogo, nada aparece. [hipótese: o Lua não chama o elemento]
- A imagem é feita com GDI (`subsart.h`): caixa escura semitransparente, texto branco, fonte que diminui de 44 px até caber. Vai numa camada quad própria do OpenXR (`xr::SetSubtitle`), no espaço LOCAL.
- A camada fica a 1,2 m, 20° abaixo do horizonte e com 90 cm de largura. Segue a posição da cabeça na hora. No giro, só depois de 30°, deslizando até a frente.
- Sobre a vista pela cabeça, a legenda original some (texto e fundo). No painel, nada muda: a camada só vai junto com a camada de projeção.
- Chaves em `[Subtitles]`: `Enable=1` (0 = legenda original), `DistanceCm=120`, `PitchDeg=20`, `WidthCm=90`, `FollowDeg=30`. Valem com o jogo aberto.
- Log: `xr: legenda pronta` (primeira imagem) e `legenda-escondida=N` na linha `hud:`.

### Ícone de ação

- Em cada passada por olho, o elemento `quest_action` vai para cima do ponto da zona que a mão escolheu: o mesmo ponto de `[Hands] Point`, projetado pelo olho e convertido para a tela 1024x768 através do plano da camada. A disparidade sai a do item. O tamanho é multiplicado por `ActionScalePct`. Tudo volta ao fim do grupo.
- Sem escolha da mão no quadro (o jogo atrasado em relação à mão), o ícone some naquela passada, em vez de piscar no centro.
- A escolha da mão ganhou histerese: a zona do quadro anterior leva `[Hands] StickyCm=8` cm de vantagem, no alcance e contra as vizinhas.
- `0x4D1130` descarta elementos fora de 0..1024 x 0..768, que é o plano de `WidthDeg` (±30° na horizontal, ±23° na vertical). Item fora disso fica sem ícone. [hipótese] O log conta `icone-fora`.
- Chaves em `[Hud]`: `ActionOnItem=1` (0 = onde o jogo pôs), `ActionScalePct=150`. Log: `icone-no-item`, `icone-fora` e `icone-sem-item` na linha `hud:`.

### Roteiro no headset

1. Andar até uma legenda: ela aparece embaixo, na frente, legível? A original sumiu?
2. Com a legenda na tela, girar a cabeça devagar para um lado (mais de 30°) e voltar. Andar com o analógico: ela acompanha?
3. Uma fala longa: a fonte cabe na caixa?
4. Se o lugar ou o tamanho incomodar, mudar `DistanceCm`, `PitchDeg` ou `WidthCm` no `shvr.ini` da pasta do jogo e salvar (vale sem reabrir).
5. Aproximar a mão de um item: o ícone fica em cima do item, firme e sem duplicar? O tamanho está bom (`ActionScalePct`)?
6. Mão no limite do alcance: o ícone pisca?
7. Item baixo, numa mesa, com a cabeça olhando para frente: aparece o ícone?
8. Passar por uma porta ou mudar de área: algo em tela cheia fica encolhido num retângulo?

## Sessão no headset (2026-12-16, 22:10–22:17)

- Legenda solta no mundo e ícone sobre o item: o usuário aprovou ("tudo funcionando perfeito"). observado
- Ao usar um item apareceu o retângulo: algo de tela cheia no grupo 0 encolhido pelo plano. O log não diz qual elemento (sem `F11`). observado
- Correção: se algum elemento visível do grupo 0 cobre quase a tela toda (largura ≥ 900, altura ≥ 650, no canto), o plano fica desligado naquela passada. O elemento cobre a vista inteira, como no jogo, e o ícone e a mira ficam onde o jogo pôs enquanto ele estiver visível. Log: `hud: tela cheia "<nome>"` na primeira vez e `tela-cheia=N` na linha `hud:`. [hipótese: o retângulo é um elemento; se for um desenho sem elemento, o log não mostra o nome]

## Ponteiro do controle nos menus (implementação, NÃO testada no headset)

### Leitura estática

- O cursor dos menus é um objeto em `[[0x7DA290]+8]`. O leitor de entrada `0x4136A0` passa a ele os eixos do mouse por `0x426320`: soma `dx * escala` em `+8` (x) e `dy * escala` em `+0xC` (y). A escala está em `[+4]` (dois floats). Depois, `0x426230` prende a posição entre `+0x10/+0x14` (mínimo) e `+0x18/+0x1C` (máximo). O byte `+0` liga tudo. observado (estático)
- `EBP+0x20` (`0x413420`) é o outro acumulador, com a flag de inverter: é a vista do gameplay, não o cursor. [hipótese]
- O espaço das coordenadas (tela virtual 1024x768 ou backbuffer) ainda não foi medido. O log `cursor:` mostra os limites.

### Como funciona

- A thread XR lê a pose `aim` de cada controle e cruza o raio com o painel: quad ou cilindro (`headmath::RayPanel`, testado em `tools/headtest`). Publica `uv` (0..1 da imagem) só quando o painel está na tela.
- No leitor do mouse (`GetDeviceData`), fora do gameplay e com o raio da mão principal no painel, o mod escreve a posição do cursor: `mínimo + uv * (máximo − mínimo)`. Com o raio fora do painel, vale o analógico, como antes.
- O clique continua sendo o gatilho (`PrimaryTrigger=menu:special0`).
- Chave: `[Controls] Pointer=1` (0 = só o analógico).
- Log `cursor:` (por segundo, quando muda): ligado, posição, limites, escala, modo e quantas escritas o ponteiro fez.
- [hipótese] O realce dos botões talvez só mude com evento de movimento do mouse. Se ficar atrasado, a saída é injetar `(alvo − posição) / escala` como mouse relativo.

### Roteiro no headset

Em cada tela: apontar o controle principal para dois ou três botões e clicar com o gatilho. O cursor do jogo vai para onde o raio aponta? O botão acende ao passar por cima?

1. Menu principal e Options.
2. Pausa durante o gameplay (`Esc` / Menu).
3. Inventário: escolher e usar um item.
4. Documentos e mapa.
5. Inspeção de um objeto, se aparecer.
6. Um minigame, se aparecer.
7. Apontar para fora do painel e mexer o analógico: o cursor anda pelo analógico?

### Sessão no headset (2026-12-16, 22:29–22:33)

- O cursor é o objeto lido estaticamente: limites (0 0)-(1024 768), escala 0,8, `on=1` nos menus e `on=0` no gameplay. O ponteiro moveu o cursor (`ponteiro=72` escritas/s, uv coerente com a posição). observado
- O cursor tremia muito. Correção: filtro "1 euro" em u e v na thread XR. `[Controls] PointerSmoothCentiHz=100` (corte parado, 1 Hz) e `PointerBeta=4` (o corte sobe com a velocidade). Lidos ao abrir o jogo.
- Os ícones voltaram a ficar ruins: a lista de `ctx+0x38` tem os dois grupos, e a busca de tela cheia pegava `hdr_effect_bloom` e `hdr_effect_depth_of_field` (grupo 1, sempre visíveis), desligando o plano. Correção: a busca considera só o grupo 0 (bit 5 de `+0x11C` zerado). observado
- Elemento de tela cheia do grupo 0 visto: `dialog_fade_sf` (0 0 1024x768), o escurecimento. observado
