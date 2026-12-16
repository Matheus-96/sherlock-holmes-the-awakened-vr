# 05 — Cabeça e estéreo (Fase 5, #38)

Confiança: **observado** (medido nesta máquina) / **[hipótese]**. Endereços valem só para o `game.exe` de SHA-1 `68cd30df…` (`00-descoberta.md`).

## Caminho de render — análise estática (REA/Ghidra)

| Endereço | Nome dado | Leitura |
|---|---|---|
| `0x4305B0` | — | um passo do laço principal: atualiza o jogo (passo fixo), chama RenderFrame e depois EndAndPresent |
| `0x447F80` | RenderFrame | `RenderCore*` em EAX. Reflexo → objetos de cena → sombra suave → `BeginScene` → mundo → flush. **Não chama Present** |
| `0x4F2DF0` | RenderReflect | chama RenderScene (`0x4AC3B0`) quando há reflexo ativo |
| `0x446540` | RenderContexts | percorre contextos de render passando o transform da câmera (`+0xEC`) |
| `0x4EBC50` | RenderShadow | passe de sombra suave (mensagens "Soft shadow") |
| `0x447CC0` | RenderWorld | desenha o mundo (câmera em ESI); inclui bloom e profundidade de campo (`0x447620`) |
| `0x447F30` | RenderFlush | descarrega o que foi acumulado |
| `0x43B0A0` | EndAndPresent | `EndScene` + `Present` |

- [hipótese] Para o estéreo, desenhar uma vez por olho, com um CamSet por olho antes, e um só Present no fim. Chamar RenderFrame duas vezes não basta: ela chama `BeginScene` (`0x43B010`) e o `EndScene` só vem em EndAndPresent. É preciso um `EndScene` entre as passadas, ou chamar as partes internas. O flush (onde [hipótese] está a interface 2D) também rodaria duas vezes. Falta provar no jogo que a segunda passada não avança animação nem partículas.
- `0x4F4BF0` (reflexo) guarda o transform (`+0xEC`) em `+0x8C` antes de espelhar, e CamApply o restaura: um transform nosso sobrevive ao reflexo.
- `0x4F3440` monta a projeção em `+0x19C` a cada CamSet. Com `+0x21C` ≠ 1 ela apenas copia a matriz de `+0x3D8`. [hipótese] Serve para impor a projeção assimétrica de cada olho. Corrigido abaixo em “Antes do estéreo”: a escrita é em `+0x19C`, refeita depois de cada `0x4F3440`.
- Depois do CamSet, `0x4F3780` ainda chama `0x4F3270` e `0x4F3D70` com a câmera. [hipótese] Planos de culling; se forem, precisam ser refeitos por olho. Corrigido abaixo em “Antes do estéreo”.

## Orientação do jogador — análise estática

`0x411220` converte o quaternion em controller `+0x3C` na base da câmera (`0x411420`). Controller = `*(*(0x7DA290)+0x14)`. A cadeia do mouse e do andar está em “Yaw do corpo”, no fim.

## Sonda de render

`src/shvr/probe.cpp`, só log. O jogo não muda.

- `F11` (além da marca) traça os 2 quadros seguintes: linhas `tr:` com as funções acima, alvos, clears, viewports, desenhos agregados, matrizes da câmera (na entrada de RenderWorld) e até 16 blocos de constantes de vertex shader por fase.
- Linha `tipo:` sempre que muda o que o quadro contém (CamSet, RenderFrame, RenderWorld, reflexo, modo, blender). Serve para escolher um sinal de tela 2D.
- A linha `jogo:` ganhou `rot=` (quaternion do controller).

### Menu, sem headset — observado (2026-12-15)

- Os 10 hooks novos de função do jogo e de desenho entraram (`MH_OK`); saída com código 0.
- Ordem do quadro no menu: `RenderFrame` (`ret=0x43096B`) → `BeginScene` → 2 `Clear` → `RenderFlush` → 5 desenhos → `EndAndPresent` → `EndScene` → `Present`. Sem RenderWorld (não há câmera no menu).
- Numa de três execuções o jogo parou de apresentar ~6 s depois de abrir (0 fps até ser encerrado à força), antes de qualquer F11; a repetição com o jogo em foco ficou em 75 fps. [relato] O usuário tinha minimizado o jogo. Mesmo sintoma da 4.2, anterior à sonda; [hipótese] lá a causa foi a mesma.

### Roteiro em gameplay (na tela; headset não é necessário)

Em cada passo, **entrar na situação e só então apertar `F11`**, esperando ~2 s antes de sair dela.

1. Carregar um save e ficar parado.
2. Andar e olhar para os lados com o mouse por ~20 s.
3. Perto de água, espelho ou piso que reflete, se houver.
4. Inventário.
5. Mapa e diário.
6. Um documento.
7. Examinar um objeto.
8. Uma conversa.
9. Uma cutscene, se houver.
10. 3ª pessoa.
11. Menu de pausa.
12. Sair pelo menu do jogo.

Depois, o `shvr.log` da pasta do jogo responde:

- a ordem completa de um quadro em gameplay e onde o reflexo roda;
- se as constantes dos shaders derivam de `+0x15C` × `+0x19C` (mudar a câmera basta);
- que sinal separa tela 2D de gameplay, e se ele pisca.

### Sessão em gameplay — observado (2026-12-15, ~3,5 min, na tela)

Log: `build/logs/shvr-5.1-sonda.log` (local). 11 marcas; saída com código 0. [relato] Conversa e cutscene vieram juntas; não havia água nem espelho. Quase todos os `F11` caíram em gameplay, antes de abrir a tela (só o do menu de pausa caiu dentro); as telas aparecem nas linhas `tipo:`.

**Ordem de um quadro em gameplay**

1. CamSet (`ret=0x4F3A1F`), antes de RenderFrame.
2. RenderReflect → RenderScene (sem desenhos nesta área) → RenderContexts → RenderShadow (às vezes redesenha um mapa de sombra 4096x4096, formato 28).
3. `BeginScene`, 2 `Clear`.
4. RenderWorld: mundo (com um `Clear` só de depth no meio) → `EndScene` → `StretchRect` do backbuffer → cadeia de pós-processo em tela cheia (1280x1024 e 640x512, cada passe com seu `BeginScene`/`EndScene`) → `BeginScene`.
5. RenderFlush (2 a 5 desenhos) → EndAndPresent (`EndScene`, `Present`).

- RenderWorld devolve uma cena aberta. [hipótese] Para dois olhos: RenderFrame → `EndScene` → copiar o backbuffer → CamSet do outro olho → RenderFrame → Present do jogo.
- O pós-processo lê o backbuffer dentro de RenderWorld, então cada olho precisa passar por ele inteiro.

**Matrizes dos shaders**

- Nos passes de RenderWorld, os 238 blocos 4x4 amostrados (`c0` e `c234`) são, transpostos, uma matriz de mundo afim vezes `inverse(+0x15C) × +0x19C`. Nos desenhos amostrados, mudar a câmera (CamSet e projeção) basta; [hipótese] vale para o resto. A amostra são os 16 primeiros blocos de cada fase: os lotes grandes e os blocos de skinning (`c0`, n=165) não foram conferidos.
- `+0x15C` é a matriz câmera → mundo (mesma de `+0xEC`), não a view. `+0x21C` = 0, ou seja, a projeção vem de `+0x3D8`.
- Só os primeiros 16 floats de cada bloco maior que 4x4 foram gravados; a sombra não foi conferida.
- `+0x19C` em gameplay: `_11`=1,35142 e `_22`=2,40253, ou seja, 73° × 45,2° (16:9) desenhados num backbuffer 1280x1024 (5:4). O FOV enviado ao headset tem de sair dessa matriz. O painel da 4.2 usa a proporção dos pixels e por isso mostra a cena 3D com cerca de 70% da largura.

**Telas 2D**

- Inventário, mapa, documentos, pausa e menu inicial aparecem como modo `Stillframe` (6) sem CamSet do update. [hipótese] Qual bloco é qual tela não foi separado.
- Sinal de tela 2D: modo 6 ou quadro sem CamSet. Para o painel isso não basta: diálogo e cutscene usam a mesma fonte do gameplay, então a vista só segue a cabeça no modo `Game`, com o blender desligado e CamSet no quadro. [relato] No passo "examinar um objeto" o usuário só coletou uma caixa de fósforos, que foi para o inventário; não abriu tela própria. A tela de inspeção de objeto continua sem teste. Nenhuma linha `tipo:` foi suprimida: não houve pisca-pisca; há no máximo 1 quadro de atraso entre o modo e o CamSet.
- Conversa e cutscene: modo `Dialog` (2), com o blender ligado por ~7 s; CamSet continua.
- 3ª pessoa: modo `3d` (10).

**Cópia no começo do quadro** — atribuída aqui ao jogo por engano: é a do próprio mod (ver “Antes do estéreo”).


## Cabeça em mono

A vista segue a cabeça com a **mesma imagem nos dois olhos**. É o teste interno antes do estéreo, sem aprovação própria.

### Análise estática (REA/Ghidra) — observado

- CamSet lê o ponteiro de EDX uma única vez (`rep movsd` de 12 dwords em `0x4F35C5`–`0x4F35D2`). Trocar o ponteiro no detour basta.
- Na fonte 4 (modo `Game`), `0x411420` regrava os 9 floats da base a partir do quaternion, sem ler o valor anterior, e `0x411220` regrava a posição. A cabeça somada no quadro anterior não volta para a entrada.
- Nas fontes que mantêm o transform anterior (0 e 1), o update copia `+0xEC`, que pode ser o nosso. O mod reconhece a própria saída e devolve o original.
- O teste de corte de câmera em `0x4F39DD` (limite 0,25 m, `0x696108`) compara a posição nova com `+0x110`, que é a da cabeça. No modo `Game` o foco segue caminho fixo (`0x4F3CF2`); [hipótese] sem efeito.
- `0x4F3270` e `0x4F3D70` recebem `+0xEC` depois do CamSet: o que vier delas (culling [hipótese]) já usa a câmera da cabeça.

### Como funciona

- `head.cpp`: no primeiro CamSet por quadro (`ret=0x4F3A1F`) decide se a vista segue a cabeça: modo `Game`, blender desligado, fonte 4, pose válida, e isso estável por 150 ms. Sair é imediato. Quadro sem CamSet ou sem RenderWorld vai para o painel; o tipo da camada segue o que foi desenhado.
- `headmath.h`: transform = yaw do jogo (do vetor "direita") + pose da cabeça relativa ao recentrar. Pitch e roll do jogo são descartados. Testado por `build\tools\headtest\headtest.exe`.
- `xr.cpp`: a thread XR publica a cabeça (prevista um período à frente); a pose usada no desenho viaja com a textura e é a enviada no `xrEndFrame`, numa camada de projeção com o FOV lido de `+0x19C`. As duas vistas usam a mesma imagem ([hipótese] o VDXR aceita; se recusar, o mod volta ao painel, a câmera deixa de seguir a cabeça e o log registra).
- `F10` recentra cabeça e painel. Ao voltar da cabeça para o painel, ele é reposicionado à frente; a referência não muda.
- Limite de 72 fps depois do `Present`, com `PresentationInterval=IMMEDIATE`.

Ini: `[Head] View` (1), `[Head] TestYawDeg` (0; diferente de 0 gira a vista sem headset), `[Video] FpsLimit` (72; 0 volta ao vsync do jogo). Um `shvr.ini` já instalado não ganha as seções novas; valem os padrões. A chave de modo mono entra junto com o estéreo (hoje só existe mono).

### Menu, sem headset — observado (2026-12-15)

`build/logs/shvr-5.1-mono-menu.log`: hooks `MH_OK`, 72 fps estável (13,5 a 14,2 ms na maior parte; um segundo com 6,6 a 21,2 ms), saída 0. **NÃO testado:** vista pela cabeça (precisa de gameplay).

### Teste na tela (antes do headset)

Com `[Head] TestYawDeg=30`: carregar um save, ficar parado sem mexer o mouse, andar, abrir o inventário, falar com alguém.

- A vista aparece girada 30° para a esquerda. Anotar para onde `W` anda: na direção do corpo (30° à direita do centro) [hipótese] ou na da vista.
- O monitor pode mostrar tearing: o vsync está desligado.
- No log, `yawjogo` das linhas `cabeca:` fica parado com o mouse parado.
- `vista: cabeca` em gameplay e `vista: painel (...)` nas telas.

### Sessão com cabeça falsa — observado (2026-12-15, ~30 s, na tela)

`build/logs/shvr-5.1-mono-tela.log`, `TestYawDeg=30`.

- `vista: cabeca (fov 73.0 x 45.2 graus)` ao entrar em gameplay; nenhum `sem mundo no quadro`.
- `yawjogo` ficou em 143,69 por 6 s com o mouse parado e só mudou junto com `rot=`: a vista não realimenta a entrada.
- [relato] `W` anda em diagonal: o movimento segue o corpo, não a câmera. O yaw do corpo continua pendente.
- `vista: painel (sem CamSet)` na saída pelo menu. **NÃO testado:** inventário (o usuário não abriu).

### Roteiro no headset

`TestYawDeg=0` (o teste falso só vale sem headset). A imagem em gameplay é uma janela de cerca de 73° × 45° presa à cabeça, com preto em volta: é o FOV do jogo, e alargar vem com o estéreo.

1. Carregar um save, olhar para a frente e apertar `F10`.
2. Olhar em volta, para cima, para baixo e inclinar a cabeça. O mundo fica parado? Algum objeto ou personagem acompanha a cabeça?
3. Mover a cabeça para os lados e para a frente (6DoF).
4. Inventário, pausa e um documento: vão para o painel, à frente? Voltando, a vista continua alinhada?
5. Uma conversa: vai para o painel?
6. Sair pelo menu.

Também relatar engasgos (primeira vez com o vsync desligado no 9On12) e se o fundo das telas 2D mostra o último quadro girado ou inclinado.

Limites conhecidos: andar segue o mouse, não a cabeça (yaw do corpo pendente); a mesma imagem nos dois olhos não dá profundidade; a tela de inspeção de objeto e o reflexo não foram testados.


### Sessão no headset — observado (2026-12-15, ~1 min)

`build/logs/shvr-5.1-mono-headset.log`. [relato] "Testei no headset, tudo certo." A imagem em gameplay parece uma tela widescreen (esperado: FOV 16:9 do jogo, a alargar no estéreo).

- O VDXR aceitou a camada de projeção com a mesma imagem nas duas vistas (sem `FALHA` nem recusa).
- 72 Hz, período médio de 13,92 a 13,93 ms com a vista pela cabeça; ponte de 0,6 a 0,9 ms em média. Primeiro pico de `unwrap` de 11 ms ao carregar.
- Conversa: painel (`modo`), e volta para a cabeça 0,17 s depois de o modo voltar a `Game`.
- Telas sem CamSet foram para o painel, reposicionado à frente.
- `F10` recentrou em gameplay.

## Antes do estéreo

Análise estática (REA/Ghidra, 2026-12-15) para as perguntas que decidem o desenho do estéreo. Tudo aqui é leitura de código; nada foi provado no jogo.

### Câmera, projeção e FOV

| Endereço | Leitura |
|---|---|
| `0x4F3010` | devolve o FOV horizontal em graus: 73 fixo, ou a variável `camera` do jogo (`camera_fov` na fonte 5) |
| `0x4F35B0` (CamSet) | a cada chamada resolve o FOV (com zoom de `+0x224`), grava o transform em `+0xEC` e o copia para `+0x15C`; depois `0x4F3440` |
| `0x4F30E0` | **só quando o FOV muda** (`+0x220`): refaz `+0x84`/`+0x88` (cotangentes, com o aspecto 16:9) e chama `0x441910` |
| `0x441910` | escreve, no objeto em `+0x3D4`, os planos do frustum em espaço local (`+0x418`) e a projeção (`+0x3D8`) |
| `0x4F3440` | copia `+0x3D8` para `+0x19C` (com `+0x21C` = 0) |
| `0x4F2A60` → `0x441A60` | a cada CamSet, leva os planos do frustum para o mundo pela câmera |

- A projeção por olho vai em `+0x19C`, sem mexer em `+0x3D8`: o CamSet seguinte recopia a do jogo, então nada vaza para o painel.
- Escrever só depois do CamSet do update **não basta**: o reflexo (`0x4F4BF0`) e a restauração (CamApply `0x4F4DE0`) chamam `0x4F35B0` dentro de RenderFrame, o que roda `0x4F3440` de novo. [hipótese] Escrever na saída de `0x4F3440`, cujos únicos chamadores resolvidos são `0x4F30E0` e `0x4F35B0`; assim o reflexo também usa a projeção do olho. Na sessão no headset (`shvr-5.1-mono-headset.log`) não houve CamApply (0 por segundo, um CamSet por quadro): aquela área não tinha reflexo ativo.
- [hipótese] Alargar o FOV é trocar o retorno de `0x4F3010` enquanto a vista segue a cabeça: projeção e frustum saem coerentes, e voltam aos 73° sozinhos. Como o vertical é o horizontal dividido por 16:9, cobrir o vertical do headset só pelo FOV pede um horizontal bem maior que o do olho (tan V ≈ 1,15 pede ≈ 128°).
- [hipótese] Melhor: o aspecto não é fixo. `0x4F30E0` o lê de `*0x7DA298` (`+0x14`/`+0x18`), ou usa 1,25 quando o byte `0x7D3DB4` está ligado. Trocar o aspecto dentro dessa função (não o global) durante a vista pela cabeça cobre os dois eixos e reduz o que se desenha duas vezes. Ela só refaz quando o FOV muda, o que já acontece na troca entre cabeça e painel se o FOV também mudar.
- Projeção do jogo: D3D, vetor-linha, mão direita (`_34` = −1), near 0,1. `headmath::EyeProjection` troca só `_11`, `_22`, `_31`, `_32` pelas quatro tangentes do `XrFovf`; o `headtest` confere as quatro bordas do FOV.

### Culling

- `0x4F3270` e `0x4F3D70` **não** montam o frustum. O primeiro chama um volume em `+0x228`; o segundo atualiza uma esfera em `+0x330` (raio `+0x3C0` = 0,2) e a visibilidade por setor (`+0x4FC`), durante o update.
- `0x4F5ED0` → `0x4F6170`: travessia por portais que começa com um só plano, o da frente da câmera, e estreita pelo contorno de cada portal. [hipótese] Não depende do FOV, e os 6 cm entre os olhos são desprezíveis: a mesma visibilidade serve para os dois.
- [hipótese] O que depende do FOV é o frustum em `+0x3D4`, coberto pelo FOV alargado.

### Tempo na segunda passada

- O relógio do jogo está em `*0x7DA268` e é avançado pelo laço principal, não pelo render. `0x40A9E0` só copia tempo e delta (`+0x18`/`+0x28`, `+0xA8`/`+0xB8`, `+0x148`/`+0x158`).
- O render lê essa cópia em RenderWorld (`0x447CC0`, que a passa ao método `+0x48` da cena), RenderFlush (`0x4D4A30`) e RenderScene (`0x4AC3B0`).
- [hipótese] Para a segunda passada não avançar nada por delta, zerar os três deltas durante ela. Duas alavancas: `0x40A9E0` já troca os deltas pelo argumento quando ele é ≥ 0 (um hook que passe 0 é a mais estreita), ou escrever em `*0x7DA268` e restaurar (pega também quem lê o global direto, como o trecho em `0x4ACF58`). Os leitores diretos dentro de RenderFrame ainda não foram classificados. Um relógio próprio em algum efeito escaparia das duas; conferir no jogo.
- RenderFlush duas vezes: [hipótese] a interface 2D fica na mesma posição nos dois olhos (disparidade zero). Aceitável até a #40.

### Cópia do backbuffer — é do mod (observado, 2026-12-15)

O `StretchRect` do backbuffer visto entre o `Present` e o CamSet é o de `xr.cpp` (`Deliver`: backbuffer → superfície de entrega ao headset). O traço escreve `Present` antes de o mod entregar o quadro, o que o fazia parecer o começo do quadro seguinte.

- Uma sonda para achar quem lia a “cópia do jogo” não registrou nada; um diagnóstico mostrou o `StretchRect` antes do `Present` real, com origem no backbuffer.
- Com o runtime ativo (`xr: estagio` no log) a cópia aparece, inclusive no menu; no teste de menu sem headset (`xrGetSystem` falhou) não houve `copia:` nem linha de estágio. A sessão da sonda que originou a dúvida tinha a entrega ativa.

Observado: a cópia do começo do quadro é do mod. **Não verificado:** leitura cruzada entre os olhos. Com duas passadas, vaza tudo o que o jogo amostrar antes de ser produzido naquela passada: a cópia da cena dentro de RenderWorld e os alvos do pós-processo são refeitos ali, mas RenderReflect e RenderScene rodam antes. Nenhuma sessão até aqui teve água, vidro ou espelho ativo; incluir uma área assim no roteiro do estéreo no headset. A sonda foi removida.

A sessão em gameplay desta rodada (`build/logs/shvr-5.1-estereo-jogo.log`) não mostrou outra novidade: as telas 2D e a 3ª pessoa foram para o painel e voltaram para a cabeça.

## Estéreo

### Análise estática (REA/Ghidra) — observado no código (2026-12-15)

- RenderFrame não tem argumentos de pilha (`RenderCore*` em EAX, `ret`); o laço principal ignora o retorno.
- CamSet termina em `ret 4`: o argumento de pilha é um ponteiro para o tempo do quadro, usado por `0x4F3440` só com `+0x21C` = 1.
- `0x4F30E0`: câmera em EAX, argumentos (tempo, FOV em graus), `ret 8`. `+0x84` = cot(FOV/2) e `+0x88` = `+0x84` × aspecto (`*0x7DA298` `+0x14`/`+0x18`, ou 1,25 com `0x7D3DB4` ligado).
- `0x40A9E0(-1)` copia os deltas de `+0x28`, `+0xB8` e `+0x158` do relógio (`*0x7DA268`).

### Como funciona

- Hook em RenderFrame: CamSet do olho esquerdo → RenderFrame → `EndScene` → cópia para a metade esquerda de uma textura 2W×H → deltas do relógio em zero → CamSet do olho direito → RenderFrame → `Present` do jogo (cópia para a metade direita).
- Projeção do olho escrita em `+0x19C` na saída de `0x4F3440`. Depois do desenho a câmera volta ao centro da cabeça com o FOV do jogo.
- FOV e aspecto do frustum alargados dentro de `0x4F30E0` para cobrir os dois olhos.
- Painel e mono usam a metade esquerda. Chaves: `[Head] Stereo` (1; 0 = mono), `[XR] DumpEyes` (0; 1 = o `F11` grava os dois olhos em BMP). Só para teste: `[Head] TestTwoPasses`.

### Testado sem headset — observado (2026-12-15)

- `headtest`: composição do olho e frustum contendo as bordas dos dois olhos.
- Menu (`Mode=1`, `TestTwoPasses=1`): hooks `MH_OK`, as duas metades completas (com texto e cursor), 72 fps, saída pelo fechamento da janela.
- Gameplay (`Mode=1`, `TestYawDeg=30`, save carregado por mouse sintético): passadas de 0,5 a 2,7 ms cada, imagem no monitor sem defeito visível (`build/logs/shvr-5.1-estereo-tela-agente.log`).
- Sem realimentação da vista: depois de entrar em gameplay, `rot=` e `yawjogo` ficaram parados por 13 s (22:45:52 a 22:46:05) com o estéreo ativo. Depois variaram, inclusive em pitch; [hipótese] mouse.
- **NÃO verificado:** a diferença entre os olhos em gameplay (nenhum BMP tirado lá), água/vidro/espelho, partículas na segunda passada, headset.

### Roteiro no headset

1. Carregar um save, olhar para a frente, `F10`. **Sem tocar no mouse por 10 s:** a vista gira sozinha? Se girar, sair e relatar.
2. Olhar em volta. Há profundidade? Escala e distâncias parecem certas? Fechar um olho de cada vez: falta algo em um deles?
3. Olhar para as bordas e girar a cabeça: algum objeto some ou aparece de repente?
4. Lareira, lâmpadas e personagens: animação ou partículas em velocidade normal?
5. Água, vidro ou espelho, se houver: os dois olhos mostram reflexo coerente?
6. Inventário, pausa, documento e conversa: vão para o painel, com largura normal, e voltam?
7. Engasgos? Sair pelo menu.
8. Se algo estranhar, repetir com `Stereo=0` em `[Head]` no `shvr.ini` e comparar.

Esperado: imagem menos nítida que a ideal (cada olho sai do backbuffer 1280x1024) e texto 2D sem profundidade.

### Sessão no headset — observado (2026-12-15, ~80 s)

`build/logs/shvr-5.1-estereo-headset.log` (local). [relato] "Funcionou tudo bem." Os itens do roteiro não foram respondidos um a um.

- Olhos a 63 mm; FOV esquerdo L-49 R45 U48 D-50, direito espelhado; frustum alargado 98° × 100°.
- Cerca de 45 s seguidos em estéreo a 72 fps, período médio do headset 13,92 ms, sem `FALHA` nem recusa da camada.
- Passadas (tempo de CPU): 0,9 a 2,0 ms a primeira, 0,5 a 1,4 ms a segunda.
- Trocas entre cabeça e painel (telas sem CamSet e conversa) e saída com código 0.

## Yaw do corpo

`W` passa a andar para onde a cabeça olha; o mouse continua girando.

### Análise estática (REA/Ghidra) — observado no código (2026-12-15)

**Mouse**

- `0x413420` soma o movimento (com sensibilidade e inversão) em `*(*(0x7DA290)+8)` `+0x24`/`+0x28`; `0x412F90` consome e zera. No modo `Game`, `0x4110E0` → `0x442240` gira a base do controller (`+0x18`) e o alvo do quaternion.
- O quaternion em `+0x3C` é a saída de um filtro de suavização do jogo (`0x4427D0`; estágios a partir de `+0x4C`, contagem em `+0x54`). Escrever no valor não persiste.
- O mouse também chama o método `+0x88` do componente do personagem (`ator+0x4C4`), que nos três controllers é vazio (`0x50FBE0`, `ret 0xC`).

**Andar**

- `0x411220` recebe o controller em EBX, a saída (3x4: direita, cima, trás, posição) em EDI e um ponteiro de tempo na pilha (`ret 4`). O andar (`0x585520` e `0x589A70`) o chama e vira o corpo para o yaw da câmera a cada quadro, mesmo parado.
- A direção do passo sai de uma função por tipo de personagem: `0x5866A0` (chamada só por `0x589A70`) e `0x584AB0` (só por `0x585520`). Componente em EAX, vetor de saída em ESI, sem argumentos na pilha. Observado no headset: o jogador usa `0x5866A0`.
- A orientação do corpo/modelo volta para a câmera: `0x621730`, `0x4F3330` (entrada do blender) e `0x5860F0` leem o transform do modelo e o gravam no controller (`0x4428D0`).

### Como funciona

- Hook em `0x5866A0` e `0x584AB0`: depois do original, o vetor do passo gira pelo yaw da cabeça (`headmath::TurnVector`). Câmera, controller e corpo não mudam.
- Alternativa descartada: girar a saída de `0x411220` no andar. Vira o corpo junto, e os pontos acima copiariam esse yaw para a câmera, somando-o duas vezes. [hipótese] Não chegou a rodar em gameplay.
- O yaw vale só enquanto a vista segue a cabeça (o do quadro anterior). Fora disso o andar é o do jogo.
- Chave `[Head] BodyYaw` (1; 0 = como no jogo). A linha `cabeca:` do log ganhou `andar=A/B` (passos virados no segundo, por caminho).

### Testado sem headset — observado (2026-12-15)

- `headtest`: o passo à frente e o lateral giram como a vista.
- Menu (`build/logs/shvr-5.1-yaw-menu.log`): hooks `MH_OK`, 72 fps, saída 0.
- Andar em gameplay ficou para o headset (abaixo); o roteiro na tela não foi executado.

### Testado no headset — 2026-12-15

- [relato] Aprovado: "perfeito, pode mergear". Sem retorno item a item do roteiro.
- Observado (`build/logs/shvr-5.1-yaw-headset.log`): 867 passos virados pela cabeça, todos por `0x5866A0` (`andar=A/0`), estéreo a 72 fps, sem `FALHA`, saída 0.

### Roteiro na tela (sem headset)

No `shvr.ini` instalado, `TestYawDeg=30` (vista 30° à esquerda); voltar para 0 depois.

1. Carregar um save, parar e apertar `W`: anda reto para o centro da tela, não na diagonal? Testar `S`, `A`, `D`.
2. Girar com o mouse e repetir.
3. Ter uma conversa, voltar e conferir que a vista não girou sozinha.
4. Sair pelo menu.

No log, `andar=A/B` mostra qual dos dois caminhos é o do jogador.

### Roteiro no headset

1. Carregar um save, olhar para a frente, `F10`.
2. Sem mexer o mouse, virar a cabeça (ou o corpo) uns 90° e apertar `W`: anda para onde olha? Testar `S`, `A`, `D`.
3. Andar virando a cabeça: o caminho acompanha, sem tranco e sem a vista girar sozinha?
4. Girar com o mouse e repetir o passo 2.
5. Abrir o inventário, falar com alguém, voltar a andar: continua certo?
6. Algo do corpo aparece ou a posição dos olhos muda ao virar a cabeça?

Se algo estranhar, comparar com `BodyYaw=0` em `[Head]` no `shvr.ini`.
