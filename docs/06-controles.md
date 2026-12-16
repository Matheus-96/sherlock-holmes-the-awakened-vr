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

## 6.2 Pendências (sondas seguintes)

- Como o jogo escolhe o objeto sob o cursor (alcance, raycast, função de picking).
- Se o corpo do Sherlock é desenhado em 1ª pessoa e como isolar as mãos (`chr_sherlock_body`).

## Resultados

_(a preencher com o log da sessão do usuário)_
