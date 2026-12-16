# 06 — Controles, mãos e interação (#39)

Confiança: **observado** / **[hipótese]**. Etapa bloqueada por #38; a sonda de entrada é só log e não depende do yaw.

## 6.1 Sonda: caminho de entrada de cada tela

`src/shvr/inputprobe.cpp`, sempre ligada, só log (não altera nenhuma leitura).

- DirectInput: patch de vtable em `IDirectInput8` (`CreateDevice`, `EnumDevices`) e em cada classe de device (`GetDeviceState`, `GetDeviceData`, `Acquire`, `Poll`, `SetDataFormat`, `SetCooperativeLevel`, `SetProperty`). O device é classificado pelo GUID: teclado, mouse, outro.
- Win32 (MinHook): `GetKeyboardState`, `GetAsyncKeyState`, `GetKeyState`, `GetCursorPos`, `SetCursorPos`, `ClipCursor`, `ShowCursor`, `SetCursor`, `PeekMessage`/`GetMessage` (A e W). Chamadas do próprio `shvr.asi` são ignoradas.
- Linhas no `shvr.log`: `in-di:` (criação e configuração), `in-chamador:` (primeira vez que cada `game.exe+RVA` usa cada API), `in:` (por segundo, só com atividade: contadores, soma do mouse, scancodes DIK pressionados, cursor visível/oculto). Casar com `tipo:` e `MARK n`.

### Roteiro (usuário no jogo, `F11` entre os passos)

1. Abrir o jogo, ficar 5 s no menu principal sem tocar em nada. `F11`.
2. No menu: mover o mouse, clicar num botão, apertar uma tecla (Enter, Esc). `F11`.
3. Carregar um save. Em gameplay: andar (WASD) 5 s, girar com o mouse 5 s, parar. `F11`.
4. Interagir com um objeto (botão do mouse), segurar o botão. `F11`.
5. Abrir o inventário, mover o cursor, clicar num item. `F11`.
6. Iniciar um diálogo e escolher uma resposta. `F11`.
7. Abrir uma tela de inspeção/mapa/minigame, se houver. `F11`.
8. Um puzzle de digitação (carta, cofre, código), digitando algo. `F11`.
9. Pausar (Esc) e fechar o jogo.

Cada passo deve ficar separado por uma linha `MARK n`.

### O que a sonda responde

- Cada tela lê DirectInput (`kbEstado/kbDados/mouseEstado/mouseDados`) ou Win32 (`GetKeyboardState`, `WM_*`)? Qual o chamador.
- Mouse relativo (`dx/dy` com `cursor oculto`) em gameplay e cursor absoluto (`GetCursorPos`/`WM_MOUSEMOVE`) nos menus [hipótese].
- Quais scancodes o gameplay usa (mapeamento de andar, interagir, inventário).
- Cooperativo (exclusivo/foreground) e se há joystick enumerado.

## 6.2 Sondas estáticas (REA/Ghidra sobre `game.exe`, SHA-1 do 0.1)

### Observado

- **Tabela de teclas do jogador: `%APPDATA%\Games\sherlock holmes - the awakened - remastered\setup.ini`, seção `[keys]`** (não está no exe). Formato `acao_N = TECLA`, até dois vínculos por ação. Os nomes usados: `KEY_A..Z`, `KEY_0..9`, `UpArrow`, `Esc`, `SPACE`, `LSHIFT`, `LCONTROL`, `RCONTROL`, `CAPSLOCK`, `PGUP`, `PGDN`, `F1..F12`, `MBTN0..2` (botões do mouse) e **`JOY0..JOY7`** (botões de joystick). Respeitar o remapeamento do usuário = ler esse arquivo, ou mapear pelo nome da ação.
- Ações da instalação do usuário:

| Ação | Teclas | Efeito [hipótese pelo nome] |
|---|---|---|
| `forward/back/left/right` | W/S/A/D e setas | andar |
| `special0` | `MBTN0`, `JOY0` | botão primário: interagir/clicar |
| `special1` | `MBTN1`, `JOY1` | botão secundário |
| `switchstance` | `LCONTROL`, `MBTN2` | agachar |
| `switchmove` | `LSHIFT`, `JOY6` | andar/correr |
| `switchcamera` | `R`, `JOY7` | trocar câmera |
| `hint` | `SPACE` | dica |
| `mainmenu` | `Esc` | menu principal |
| `gamemenuinventory` | `I`, `JOY5` | inventário |
| `gamemenudialog` | `E` | diálogos |
| `gamemenudocuments` / `maps` / `reports` | `T` / `C` / `N` | documentos, mapa, relatórios |
| `hot1..hot9` | `1..9` | atalhos |
| `nextitem` / `previtem` | `]` / `[` | itens |
| `scrollup/down` | `PGUP/PGDN` | rolar |
| `alwaysrun` / `automove` | `CAPSLOCK` / `RCONTROL` | correr/andar sozinho |

  O `C` visto na sonda de entrada é o mapa. Fora de teclas, `[camera] sense`, `invert_camera` e `[mouse] sense` ficam no mesmo arquivo.
- O jogo **já tem o conceito de botões de joystick** (`JOY0..7`), mas só mapeia botões: não foi criado nenhum device de joystick na sessão (sem controle conectado), e não há eixos na tabela. Andar e olhar continuam por teclado e mouse.
- Leitor de entrada: `FUN_004136a0` (`0x004136A0`, contém `game.exe+0x1379C`). Faz `Acquire` (vtable `+0x1C`), `Poll` (`+0x64`) e `GetDeviceData` (`+0x28`) com `cbObj=0x14`, buffer de 500. Cada evento passa por `FUN_004119c0` (traduz o offset DirectInput num código do jogo; `0x9A` = ignorado). Códigos `0` a `4`: eixos do mouse (`0,2` = X, `1,3` = Y, `4` = roda), com valor ignorado se `|v| > 1000`; viram `FUN_00413420`/`FUN_00426320` (X,Y) e `FUN_00415350`/`FUN_00413460` (roda). Códigos `>= 5`: botões/teclas, empilhados numa fila `{codigo, pressionado = (data>>7)&1, tempo}` consumida depois.
- Mensagem de erro `Failed map virtual button [special0] to setup` em `0x4155F9` (referência única): o mapeamento ação → tecla é feito ali, a partir de `setup.ini`. `btnSpecial0` (nome de script) tem referência única em `0x4284A6`.

### Scripts do jogo e como a interação funciona (sonda 1)

- observado: o `game.pak` é uma sequência de blocos `[01][u32 comprimido][u32 descomprimido][zlib]`, 4576 blocos, **sem nomes de arquivo**. `tools/pakdump.py` extrai os 252 blocos que são scripts **Lua** (texto, `function ...`). Saída em `build/lua/` (ignorada pelo git; são arquivos do jogo, não distribuir). Os números abaixo são o índice do bloco.
- observado: o jogo tem **dois modos de jogo**: `"auto"` (2D, ponto-e-clique, ícone `ico2d_mode`) e `"fps"` (3D, ícone `ico3d_mode`); há também `"sprite"`. A ação `switchcamera` (`R`/`JOY7`) é a candidata a alternar [hipótese: não li o script que a trata]. Para VR o modo é o **`fps`**.
- observado, **modo `auto`** (bloco 3863, `game_core_onWalk`): clique com ação sob o cursor (`world:getActionLayer()` ou `world:getActionModel()` diferente de `"none"`) chama `quest_action_Click()`; senão tenta andar até o ponto do cursor com `world:catchAim("aimPoint")`.
- observado, **`quest_action_Click`** (bloco 3950): usa `world:getActionModel()` (e `getActionName()` se o objeto tem mais de uma ação) como o objeto sob o cursor; ignora clique no personagem principal; descobre a ação em `quest:getAction(...)`; **no modo `fps`, porta (`door_open`) vai para `td_core_door_click`**; o resto vai para `quest:action(objeto, acao)`. O objeto sob o cursor vem do **motor** (`getActionModel`), não de script.
- observado: **cada objeto tem um alcance de ação**: `action_distance` (3D) e `action_distance2D`, `action_min_distance` e `action_min_distance2D`, definidos por script de quest (`quest_distance_set`, bloco 3950; `sys_core_setAction`, bloco 4034, grava `obj.action_distance`). Os valores estão nos dados do quest, não vi o valor típico. O alcance "do próprio jogo" que o escopo pede está nesses campos.
- observado: o cursor muda de ícone pela ação sob ele (`quest_action_az`, `switch_set_cursor("game_core", acao)`); no modo `fps` mostra uma imagem de ação ligada ao modelo, e há uma mira (`game_aim_*`, tipo vindo de `setup_game_getAim`) no centro da tela (`x = (1024 - largura)/2`).
- observado: o "picker" (`picker_Over`/`picker_Out`, bloco 3937) é **ferramenta de debug** (mostra nome do modelo, distância e destaque com `obj:highlight`), só ligada com `picker_mode`. Não é a interação do jogo.
- observado: engine expõe ao script, em `world`: `getActionModel`, `getActionName`, `getActionLayer`, `getCursorInCurrentArea`, `catchAim`, `distance2object`, `object`, `getPickerModel`.
- **Consequência [hipótese]:** no modo `fps` a mira é o centro da tela e o motor já responde `getActionModel` para o que está nela, sem eu escrever raio nenhum. Dois caminhos para a mão apontar: (a) mover a vista/mira (mouse injetado) até o objeto, que casa com cabeça e yaw, mas não com a mão; (b) fazer o motor testar a partir de um raio da mão. (b) exige achar a função nativa de `getActionModel` e o ponto que ela lê (não achada). O "mouse só na horizontal" do #38 já se refere à vista.
- observado (nativo, `game.exe`): `getActionModel`/`getActionName`/`getActionLayer` são registrados na tabela de `FUN_005d1a90` (string `getActionModel` em `0x68dc00`, referência única em `0x5d263e`). A função `0x5d1480` lê `dword [objeto + 0x3a0]` (instrução `0x5d14d1`); `0x5d1451`, na função vizinha, lê o mesmo campo. [hipótese] `0x5d1480` é o handler de `getActionModel`; a ordem nome/handler no registro é ambígua e não foi resolvida.
- observado: o campo `+0x39c`/`+0x3a0` do objeto da cena é zerado no construtor `FUN_004f3fc0` (que também zera `+0x374`) e escrito por `FUN_004f3780` (`0x4f3820`, `0x4f3830`, `0x4f384c`), `FUN_004f31a0` (`0x4f31b7`, `0x4f31c4`), `FUN_004eceb0` (`0x4ecefe`, `0x4ecf04`) e `FUN_004ecd10` (`0x4ecd56`, `0x4ecd5c`). O campo é o par que `getActionModel` consulta. **Qual dessas rotinas roda por quadro e de que ponto de tela/mira ela parte: não lido.** O pseudocódigo de `FUN_004f3780` (6,8 KB) veio comprimido e não foi lido.
- Não vi se o modo `fps` usa o cursor livre no gameplay ou só a mira central.

### Pendências

- **Picking, continuação:** achar quem dispara `onPickerOver` (índice do evento na tabela `0x782070`) e a função de raio/teste de colisão sob o cursor; extrair os scripts Lua do `game.pak` para ver o alcance de interação.
- **Como o jogo escolhe o objeto sob o cursor** (alcance, raio, função de picking): partir do consumidor de `special0` (`0x4284A6`) e da fila do leitor. Não analisado ainda.
- Se o corpo do Sherlock é desenhado em 1ª pessoa e como isolar as mãos (`chr_sherlock_body`).
- O `WM_CHAR` do texto: sem dado (ver resultados da sonda de entrada).

## Resultados da sonda de entrada (sessão de 2026-12-15, 23:07 a 23:10)

Sessão do usuário, `shvr.log` com 1528 linhas. Passos 6 (diálogo) e 8 (puzzle de digitação) não existiam no trecho do save: **sem dado** sobre eles. Os `F11` seguem a numeração do roteiro; sem os passos 6 e 8, os marcadores 6 e 8 caíram em outros passos (ver nota abaixo).

### Observado

- **Um só caminho para teclado e mouse, em todas as telas vistas** (menu, gameplay, inventário, inspeção): DirectInput 8, `GetDeviceData` com buffer (`SetProperty` BUFFERSIZE = 40, pedidos de 500 eventos, `cbObj` = 20). **Nenhum `GetDeviceState`.** O leitor é um só: `game.exe+0x1379C` (`0x0041379C`), para teclado e mouse.
- O jogo faz `Acquire` e `Poll` nos dois devices a cada quadro (144/s a 72 fps) e lê os dois a cada quadro.
- Devices: mouse `GUID_SysMouse` (cooperativo EXCLUSIVE|FOREGROUND, formato 16 bytes, 7 objetos, `flags=0x2` relativo), teclado `GUID_SysKeyboard` (NONEXCLUSIVE|FOREGROUND, 256 bytes). O jogo cria mais 7 devices a partir de `EnumDevices(type=0, ALLDEVICES)`, todos com **formato de mouse**; nunca foram lidos (`kind=3` sem `GetDeviceData`). **Nenhum joystick/gamepad** é criado ou lido.
- **Menus e inventário usam o mesmo mouse relativo** (`dx/dy` do DirectInput) com o cursor do Windows oculto: o cursor visto no menu é desenhado pelo jogo. Botão esquerdo chega como bit 0 (`botoes=0x1`).
- Cursor do Windows: `ShowCursor` e `SetCursor` pelo jogo em `game.exe+0x1E77C2`, `+0x1E78B1`, `+0x1E7D92`; `SetCursorPos(640,512)` e `ShowCursor` vêm de **dentro do `DINPUT8.dll`** do sistema (reacquire do mouse exclusivo), não do jogo. Nos trechos com cursor visível e sem leitura DI, o jogo estava sem foco (o usuário apertou Alt, `DIK 0x38`, para consultar o roteiro) [observado: a leitura DI some e volta com o Alt].
- Scancodes de gameplay vistos (DIK, hex): `11 1E 1F 20` = W A S D, `17` = I (a tela 2D de modo=6 com `cam=0 render=1` que se seguiu é o inventário), `01` = Esc, `2E` = C (função não conferida), `57` = F11 (do mod).
- Win32 em paralelo ao DI, sempre: `PeekMessageA` em `game.exe+0x3122B`; chegam `WM_KEYDOWN`/`WM_CHAR` com as teclas, e `GetKeyboardState` em `game.exe+0x1E7C89`. `GetAsyncKeyState` 72/s vem do `DINPUT8.dll` e do driver de vídeo (AMD), não do jogo. `WM_MOUSEMOVE` quase não aparece (cursor preso).
- `WM_outra` chega em volume proporcional ao movimento do mouse (100 a 130/s com o mouse em movimento). [hipótese] mensagem interna do jogo ou do `dinput8`; tipo não registrado.

### Consequências para a implementação [hipótese de projeto, a validar]

- Dar para o jogo mouse e teclado virtuais no próprio `GetDeviceData` (patch de vtable na classe do mouse e do teclado, como a sonda faz): cobre andar, olhar, interagir, inventário e menus, sem tocar em Win32. Mouse relativo: o ponteiro do controle vira `dx/dy`.
- Teclas viram eventos DIK (`ofs` = scancode, `data` bit 0x80). Mapear para a **tabela de teclas do jogo**, não para teclas fixas: ainda não sei onde fica essa tabela.
- Texto (puzzle de digitação, nome de save): o jogo recebe `WM_CHAR` e chama `GetKeyboardState`; o teclado virtual provavelmente precisa postar `WM_CHAR` além do DIK. **Sem dado**: precisa de uma tela de digitação (nome do save, por exemplo).
- Nota sobre os `F11`: o usuário apertou cada `F11` ao fim do passo; com os passos 6 e 8 ausentes, os blocos entre `MARK 5` e `MARK 8` são inspeção/mapa e pausa.

### Pendências

- Tela de digitação (WM_CHAR vs DIK): reroteirizar com o nome do save ou outro campo de texto.
- Diálogo (escolha de resposta): não coberto.
- Onde fica a tabela de teclas do jogo e quais ações o jogo lê (ver 6.2).

## Resultados da sonda de runtime do picking (sessão de 2026-12-15, 23:31 a 23:34, no monitor, sem headset)

`probe.cpp` (`PickSample`, linhas `pick:`) replica a leitura de `0x5d1480`: global `0x7da260` → índice `+0x1c` na tabela `+0x10` → handle resolvido por `0x43c970` → objeto → índice `+0x3b0` na tabela `+0x3b8` → cena → campos `+0x39c` e `+0x3a0`. Roteiro do usuário: parede vazia, item de longe e de perto, porta de longe e de perto, bordas da tela, interagir; mais dois `F11` extras.

### Observado

- **A cadeia de ponteiros está certa.** `estado=1` o tempo todo em gameplay; a cena é `0794BF38`, o **mesmo** endereço da câmera (`cam: 0794BF38` nas linhas por segundo). O global `0x7da260` valia `047B0EC0`. Antes de carregar o save, `estado=0`.
- **`+0x39c` e `+0x3a0` sempre têm o mesmo valor** e é um **inteiro, não texto** (`texto=""`): `0` quando nada está sob a mira, `0x10D` num alvo e `0xA9` noutro. Alterna entre 0 e o valor conforme a mira entra e sai do objeto (várias vezes por passo, com a vista em movimento).
- Valores por passo (os `MARK` do usuário): `0x10D` nos passos do item (23:32:02 a 23:32:27, e de novo às 23:33:37); `0xA9` nos passos da porta (23:32:49 a 23:33:03, e às 23:33:53). Sem mira em nenhum alvo (parede) o valor ficou 0.
- Nos 27 s do passo do item e nos 8 s do passo da porta, o primeiro `pick:` não nulo só aparece **depois que o usuário se aproximou**: a diferença em que o alvo entra em jogo é de alcance, não de mira. O log não tem a distância; só a posição da câmera por segundo (`cam:`), por exemplo `(-9.87, -0.33, 58.62)` no instante da primeira detecção do item (23:32:02).
- Durante a interação (23:33:05 a 23:33:32) o valor ficou em `0xA9`, sem mudança.
- Mapeamento do id para objeto (`10D` item, `A9` porta) é **inferido pelo tempo dos passos**, não confirmado por nome.

### Consequências [hipótese]

- O resultado do picking é **um inteiro (id do objeto) em `cena + 0x3a0`**, atualizado todo quadro pelo motor a partir da mira. A mão pode ler esse campo para saber o que está sob a mira, e o jogo já usa a mira central; para a mão apontar, a mira do jogo precisa ser movida para onde a mão aponta, ou o picking precisa partir do raio da mão (ainda não achada a função que o calcula).
- **Falta:** o alcance numérico (`action_distance`), a função que escreve `+0x3a0` por quadro (`FUN_004f3780` e vizinhas) e se ela usa a câmera ou um raio.

## Quem escreve o picking (sondas de contador e de watchpoint, 23:36 a 23:41)

- observado (contadores): entre as rotinas candidatas, só `FUN_004F3780` roda por quadro (71 a 74 vezes por segundo, a 72 fps), chamada de `0x4B1B40`. `getActionModel` (`0x5D1480`) não foi chamada nenhuma vez durante a sessão de mira; o script o lê só quando precisa (clique).
- observado: `0x4F3780` contém o ciclo de eventos do picker (bytes `0x4F37F0`..`0x4F385F` decodificados à mão): se `cena+0x3a0` (objeto atual) difere de `cena+0x39c` (candidato do quadro), dispara o evento 8 para o antigo (picker out), grava `+0x3a0 = 0`, e se há candidato grava `+0x3a0 = candidato`, dispara o evento 7 (picker over) e zera `+0x39c`. Os eventos 7 e 8 correspondem a `onPickerOver`/`onPickerOut` [hipótese pelos nomes].
- observado (watchpoint de escrita por hardware em `cena+0x39c`/`+0x3a0`, thread do jogo): `+0x39c` é escrito, a cada quadro em que há objeto sob a mira, por `0x43C9E8` (grava 0), `0x43CA19` (grava o id) e `0x4F4632`/`0x4F4634`; `0x4F3852` (zera, em `0x4F3780`) escreve em todo quadro. `+0x3a0` só muda nas transições (`0x4F3836` grava o id, `0x4F3826` grava 0).
- observado: `0x43C9E0` (58 bytes, chamada só de `FUN_004F4440`) é um "atribui handle": mantém os 8 bits altos e grava em `[edi]` o campo de 24 bits com o id do objeto (`[obj+4]`). Logo `+0x39c` é um **handle de objeto** (24 bits de id, 8 de geração/flag).
- observado (pseudocódigo lido de `FUN_004F4440`, chamada de `0x469b90`): calcula uma direção normalizada e um comprimento a partir de `FUN_004F4650`, lê uma posição em `this+0x110..0x118`, e chama **`FUN_00623800(origem*, direção*, comprimento, 0x99)`** com retorno em ponto flutuante, que é um **raycast**. Se `comprimento - distância <= 0.5`, atribui o handle com `FUN_0043C9E0`. `FUN_004F4650` foi lido (ver abaixo).

## Como o jogo escolhe o objeto (leitura estática completa) e o plano para a mão

Lido inteiro (pseudocódigo completo de `FUN_00469B90`, `FUN_004F4440`, `FUN_004F4650`, bytes de `0x43C9E0`):

- **Não é um raio a partir do cursor.** O jogo testa, objeto por objeto, as **zonas de ação** de cada objeto: `FUN_00469B90` percorre um vetor de zonas (base `[edi+4]`, quantidade `[edi+0xC]`, passo `0x1AC`).
- Por zona, com a flag `zona+0x194 & 1`: o alcance é `zona+0x198` se não for zero, senão `câmera+0x3C4`. A zona é **descartada** se `dist²(câmera+0x110, zona+0x174) > alcance² + zona+0x184`. `câmera+0x110..0x118` é a posição da câmera; `zona+0x174..0x17C` é o centro da zona. [hipótese] `zona+0x184` é o raio da zona ao quadrado.
- Quem passa chama `FUN_004F4440(objeto, índiceDaZona)`: lança um raio da câmera até a zona (`FUN_00623800`, flags `0x99`) e aceita a zona se o raio chega a menos de 0,5 dela (sem obstáculo). Entre as aceitas, fica a mais perto do **centro da tela** (`512,384` numa tela virtual de 1024x768) ou do cursor, conforme o modo: `FUN_004F4650` projeta o ponto `zona+0x188` (tabela `mundo+0x6D0`, passo `0x1AC`) e devolve a distância² na tela.
- O resultado é o **handle** gravado em `câmera+0x39C`: `(id do objeto & 0xFFFFFF) | (índiceDaZona << 24)` (bytes de `0x43C9E0` e `0x4F4628..0x4F4634`). Por isso o item deu `0x10D` (zona 0).
- No modo 2D (outro ramo de `0x469B90`) o teste é pelo cursor (`FUN_004688C0`).

### Plano para a interação pela proximidade da mão [hipótese de projeto]

- Manter `FUN_00469B90` do jogo (enumeração das zonas e o filtro de alcance pela câmera, que não atrapalha: a mão fica a menos de 1 m da cabeça).
- Substituir a decisão de `FUN_004F4440` (hook): em vez do raio da câmera e do centro da tela, medir a distância da **mão** (pose do controle, levada para as coordenadas do jogo como a cabeça em `head.cpp`, 1 u = 1 m) até o centro da zona `+0x174`, aceitar se estiver dentro do raio da zona mais uma folga (ini), e ficar com a mais próxima no quadro. Gravar o handle no mesmo formato em `câmera+0x39C`. O resto (eventos over/out em `0x4F3780`, `getActionModel`, clique do script) continua do jogo.
- O grip vira `special0` (botão 0 do mouse injetado no `GetDeviceData`), que chama `quest_action_Click` sobre o objeto escolhido.
- Precisa de teste no headset só na aprovação; a sonda `raio:` deixa de ser necessária.

## Implementação 5.2: controles Touch e interação pela mão (2026-12-16, NÃO testada)

Decisão do usuário: a proximidade da mão escolhe o objeto; **só o grip aciona** (`01-escopo.md`).

### Fatos lidos para a implementação (leitura estática, observado)

- **ABI de `FUN_004F4440`**: a câmera vem em ECX (`mov edi, ecx`). Na pilha ficam `(objeto, índiceDaZona)`, e a função sai com `ret 8`, o equivalente a um `__fastcall` com EDX sem uso. Prólogo: `6A FF 68 98 59 65 00 64 A1 00 00 00 00 50 64 89`. Nenhum outro registrador entra (EAX é sobrescrito na primeira instrução).
- `FUN_004F4440` roda **uma vez por zona candidata**, não uma vez por quadro. Antes do raycast há um teste de visibilidade, `câmera+0x3D4` (vtable `+8`), com uma esfera de 0,05 em `zona+0x188`, feito só quando `byte[0x65F114 + modo] == 0`. A zona usada é `[objeto+0x6D0] + zona*0x1AC`. Entre candidatas, o jogo troca o handle só se a nova está mais perto do centro da tela do que a gravada em `+0x39C` (ou em `+0x3A0`, se `+0x39C` está vazio).
- `FUN_00469B90` escolhe o ramo 2D (cursor, `FUN_004688C0`) quando `byte[0x65D2DC + modo] != 0`. No modo 1 (Game), `0x65D2DC[1]` e `0x65F114[1]` valem 0: 3D, centro da tela e teste de visibilidade ligados.
- **`FUN_00468E90` roda antes de `FUN_004F4440` e filtra a zona** (pseudocódigo lido inteiro). Ela recusa a zona se:
  - faltam as flags do objeto: `[obj+0x148]` com os bits 8 e 2, e `[obj+0x14C]` com o bit 0x10;
  - o ponto de ação `zona+0x188` dá produto escalar positivo com `câmera+0x104`. [hipótese] `+0x104` é o eixo "trás" da câmera; então o teste quer dizer "atrás da câmera", e o oposto desse produto é a profundidade;
  - a profundidade passa de `zona+0x1A4` (máximo) ou fica abaixo de `zona+0x1A0` (mínimo), quando esses campos são maiores que 0;
  - um raycast da câmera (`câmera+0x110`) até `+0x188` (`FUN_00623800`, flags `0x93`) bate em algo a mais de 0,5 antes do ponto;
  - o retângulo que envolve os cantos projetados (`FUN_004F42D0`) não toca a tela de 1024x768. Entram os cantos da caixa da zona (8 pontos em `zona+0x84`, passo `0xC`) que estão à frente da câmera;
  - sobram menos de 3 pontos depois do recorte. Os pontos são os cantos projetados mais os 4 cantos de um quadrado de lado `zona+0x1A8` centrado na caixa projetada, e `FUN_00468B20` (não lida) descarta parte deles.
- A zona aqui vem de `[edi+4] + zona*0x1AC` com o ponto em `+0x188`, o mesmo deslocamento que `FUN_004F4650` lê em `[obj+0x6D0]`.
  Consequência: a oclusão continua sendo do jogo, e **a mão só escolhe zonas ao menos em parte na tela da câmera** (com a cabeça aplicada, a vista da cabeça). Alcançar algo fora da vista não funciona sem outro hook. A regra foi lida no código; o efeito no headset ainda não foi testado.
- O leitor de entrada (`FUN_004136A0`) só processa a leitura quando o `GetDeviceData` devolve exatamente `DI_OK`. **Com `DI_BUFFEROVERFLOW` a leitura inteira é ignorada.** Eixos do mouse com `|v| > 1000` viram 0.
- Tabelas de nomes de tecla no `game.exe`, com entradas de 0x28 bytes (DIK/DIMOFS em `+4`, ponteiro do nome em `+0xC`):
  - mouse em `0x6BC740` (8 entradas: eixos X/Y/roda; `MBTN0..4` = DIMOFS `0x0C..0x10`);
  - teclado em `0x6BCDF8` (102 entradas, `KEY_A` = DIK `0x1E` etc.);
  - uma terceira em `0x6BC880` (35 entradas) [hipótese: joystick].
- Mouse X: `FUN_00413420` (vista, `x += dx * sensibilidade`) e `FUN_00426320` (cursor). Contagens por grau: **sem dado**, medidas no log `giro:`.
- [hipótese] Geometria da zona. `FUN_00468670` monta a zona e chama o método `+0x14` (`FUN_00440150`) do volume em `zona+0x80`. Esse método preenche:
  - a caixa: `FUN_00440DE0` com base `zona+0x84`, que grava 8 cantos em `zona+0x84` (os mesmos que `FUN_00468E90` lê, observado);
  - a esfera: `FUN_004416C0` grava raio e raio² em `base+0x60`/`+0x64` e a matriz em `base+0x30`.

  Se a base da esfera é `zona+0x120` (não conferido), o centro fica em `+0x174`, o raio em `+0x180` e o raio² em `+0x184`. Isso casa com o filtro de `FUN_00469B90`. O ponto de ação, transformado para o mundo, fica em `+0x188`. O log `mao-pick:` mostra os quatro valores para conferir.
- [hipótese] `[objeto+0x6D0]` é o mesmo vetor de zonas que `FUN_00469B90` percorre em `[edi+4]`: os dois têm o ponto de ação em `+0x188`. O original de `0x4F4440` lê o ponto em `+0x6D0`, e o mod lê dali também.

### O que o mod faz

- `src/shvr/controls.cpp`:
  - **Mapa de ações**: `[keys]` do `setup.ini` (primeiro vínculo de teclado ou mouse, `JOYn` ignorado) → nome → DIK/DIMOFS pelas tabelas do próprio jogo. Linhas `controles:` no início do log.
  - **Injeção** no `GetDeviceData` do teclado e do mouse (a vtable da sonda de entrada): eventos acrescentados ao buffer, com o mouse em fatias de até 900. O destino de cada botão é escolhido no aperto e fica travado até soltar. Uma contagem de apertos impede que um toque curto se perca. O modo (gameplay em 1ª pessoa ou menu) só troca depois de 0,15 s estável.
  - **Andar** no analógico da mão de apoio (`forward/back/left/right`, com histerese). **Giro** no analógico da mão principal como dx de mouse, suave ou snap (`[Controls] Turn`). O yaw do jogo gira e a cabeça compõe por cima, como no #38. Fora do gameplay, o mesmo analógico move o cursor (dx/dy).
  - **Botões** por papel em `[Buttons]`, com canhoto em `[Controls] Hand=L`. Padrão:
    - grip principal = `special0`, gatilho principal = `special0` só nos menus;
    - A = inventário, B = `special1`, X = `hint`, Y = documentos;
    - Menu (toque) = `mainmenu`, clique do analógico de andar = `switchmove`.
  - **Segurar Menu 1 s recentra** (o F10 não é alcançável no headset).
- **Mão**: o grip do controle vem com a mesma referência de recentrar da cabeça (`xr.cpp`). No mundo do jogo, a mão fica em posição da câmera do jogo + yaw do jogo × pose relativa. É o termo de posição de `headmath::Compose`, 1 u = 1 m.
- **Hook em `0x4F4440`** (gameplay 3D: `modo == 1`, `0x65D2DC[modo] == 0`, câmera em 1ª pessoa, mão válida):
  - o original não roda, então não há segundo raio da câmera, centro da tela nem esfera de visibilidade (a visibilidade e a oclusão de `FUN_00468E90` já passaram);
  - a zona é aceita se `|mão − zona+0x174| ≤ √(zona+0x184) + ReachSlackCm`;
  - entre as aceitas no quadro, fica a mais próxima: `(id & 0xFFFFFF) | (zona << 24)` em `câmera+0x39C`;
  - o filtro de alcance pela câmera de `FUN_00469B90` continua (o alcance do próprio jogo);
  - over/out, `getActionModel` e o clique do script continuam do jogo.
- Sem mão (headset sem controle) e com `TestHandCm=0`, o original roda: a mira do jogo volta.
- **Teste sem headset**: `[Hands] TestHandCm=40` põe uma mão falsa 40 cm à frente da câmera, na direção completa da vista (o pitch do mouse entra: no monitor dá para apontar a mão). A mão do controle sempre tem prioridade. O teclado e o mouse físicos continuam valendo.
- **Calibração do giro**: com `AutoCalibrate=1`, o valor medido em `giro:` (mouse físico ou analógico) é gravado em `[Controls] CountsPerDeg`, no máximo a cada 10 s. A sessão no headset já começa com o valor medido no monitor.
- Fora de escopo agora: diálogo, digitação (`WM_CHAR`), mãos visíveis.

### Roteiro de teste (uma sessão; monitor primeiro, headset na mesma instalação)

Na instalação, o agente acrescenta ao `shvr.ini` do jogo as seções novas, com `TestHandCm=40` e `PickLog=1`. As outras chaves ficam no padrão.

**A. No monitor, sem headset (teclado e mouse):**

1. Carregar o save. Girar com o mouse devagar para os dois lados por uns 5 s. `F11`. *(mede contagens por grau: `giro:`)*
2. De 1,5 a 2 m de um item, mirar nele: **não deve aparecer ação** (no jogo original apareceria). `F11`.
3. Chegar perto até a mão falsa (40 cm à frente, na direção da vista) encostar no item: a ação aparece. Clicar com o botão esquerdo. `F11`.
4. Porta: mesmo teste (de longe nada, de perto aparece), apontando a vista para a maçaneta. `F11`.
5. Se houver neste trecho: escolher uma resposta num diálogo, e digitar um nome de save. `F11` em cada um. *(dado que falta: diálogo e `WM_CHAR`)*

**B. No headset (aprovação), mesma instalação (a mão do controle tem prioridade sobre a de teste):**

6. Andar no analógico esquerdo, girar no direito (suave). Recentrar segurando Menu. `F11`.
7. Encostar a mão direita num item **que esteja à vista**: o ícone de ação aparece. Apertar o grip: interage. Sem o grip, nada acontece. `F11`.
8. Porta: mão perto da maçaneta e grip. `F11`.
9. A = inventário: mover o cursor com o analógico direito e clicar com o gatilho. Menu (toque) = pausa. `F11`.
10. (opcional) `Turn=snap` ou `Hand=L` no ini e repetir 6–7.

O que o log responde:

- `controles:` mostra o mapa e o modo; `giro:` mostra as contagens por grau.
- `mao:` e `mao-pick:` mostram as distâncias, o raio e o alcance. Isso confirma se `+0x184` é raio² e se `+0x174` ou `+0x188` é o melhor ponto.
- `pick:` mostra o `+0x3A0` do jogo, para conferir que a escolha da mão chegou ao objeto atual.
- `in:` (sonda de entrada) mostra os botões injetados e, no passo 5, o caminho do diálogo e da digitação.

### Resultado no headset (2026-12-16, `shvr.log` das 07:47)

- [relato] O usuário disse que tudo **funcionou perfeitamente**: andar, girar, interação pela mão com o grip, inventário e menu. Único problema: **o ícone de ação (a mão) sobre o item fica desfocado**, como se estivesse numa posição diferente em cada olho.
- observado no log:
  - `mao-pick:` escolheu a zona com `d174=0.66`, `d188=0.63`, `r180=sqrt184=0.41` e alcance 0,66. Isso bate com `+0x184` = raio² e com o raio em `+0x180`.
  - `giro:` mediu de 6,0 a 10,3 contagens por grau. O ini ficou com `CountsPerDeg=8.04`.
- Causa provável, pelo código Lua (bloco 3861, `game_aim_initialize`): no modo `fps`, a mira e o ícone de ação são uma imagem 2D no **centro da tela** virtual (`x = (1024 - largura)/2`, `y = (768 - altura)/2`). Não acompanham o objeto.
  - [hipótese] O RenderFlush roda uma vez por olho e desenha a imagem no mesmo pixel nas duas metades. Só que o FOV de cada olho é assimétrico (esquerdo L-49 R45, direito L-45 R49). O centro da imagem de cada olho fica cerca de 4,3° para o lado de fora: −4,3° no esquerdo, +4,3° no direito. Na prática, os dois olhos veem o ícone com cerca de 8,6° de divergência, que não dá para fundir. Por isso parece desfocado ou duplo.
  - Correção: desenhar a camada 2D de gameplay por olho, como um plano parado à frente da cabeça (deslocar cada olho pela projeção dele). Isso também corrige a mira e o HUD, então é o escopo da #40 (`05-cabeca-estereo.md` já aceitava a disparidade zero da interface até a #40).

