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

### Picking: o que se sabe até aqui (sonda 1, parcial)

- observado: o jogo é scriptado em **Lua via luabind**. `FUN_005d1a90` registra a tabela de funções que os scripts chamam: `picker_enable`, `quitGame`, `setEvent`, `getEvent`, `setCameraPose`, `set_fps_pose`, `set_fps_offset`, `getActionModel`, `getActionName`, `getCursorInCurrentArea`, `getActionLayer`, `setMainCharacter`, `enum_obj`, `enum_obj_name`, `enum_obj_find`, `object`, `light`, `particle`, `sprite`, `collision`, `testObjectAim`, `camera_effect`, `build_rain`, `catchAim`, `alignAim` (duas versões), `setGroupVisibility`, `link_objects`, `unlink_object`, `distance2object`, `openWeb`, `importExternalTexture`; e um laço que registra nomes de evento de `onMouseOver` (`0x782070`) até `0x7820d0`.
- **Como ler esse registro:** em cada chamada o handler é o passado por ponteiro a uma variável atribuída **na linha anterior** (a ordem do pseudocódigo defasa em um). Associar nome e handler pelo ponteiro, não pela atribuição na mesma linha.
- observado: **`picker_enable` tem handler vazio** (`0x491650` é só `return`).
- observado: `testObjectAim` → `0x5d0f00`: monta `"aim_%s"` com o nome recebido, passa para minúsculas e consulta `FUN_006232a0`; devolve se existe. É um teste de existência de "mira" por nome, não de raio.
- observado: `catchAim` → `0x5d0ea0`: se há cena carregada, chama `FUN_004b57b0` sobre o objeto da cena corrente; senão loga "Can't update current scene aim point: load scene first". Ou seja, o jogo mantém um **ponto de mira da cena** (aim point), atualizado por script.
- observado: `onPickerOver` e `onPickerOut` são nomes de evento (`0x666604`, `0x6665f8`), com 36 referências de dados (vtables/tabelas de classe, `0x6b5674` a `0x7a3cec`). Não sei ainda quem dispara.
- **Não lido ainda:** os handlers de `getActionName` (`0x5d1480`), `getActionLayer` (`0x5d1380`), `getCursorInCurrentArea` (`0x5d1310`) por essa regra de ponteiros, `collision` (`0x5d0f70`) e `FUN_004b57b0`. Qualquer conclusão sobre eles seria hipótese.
- [hipótese] A escolha do objeto sob o cursor é do motor, a partir do ponto de mira da cena, e responde ao cursor do jogo, que o mouse relativo injetável já move. Falta achar a função nativa de teste de raio/colisão e o alcance.
- Os scripts Lua (regras de alcance e interação) ficam no `game.pak`, comprimido (zlib). Ainda não extraído.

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
