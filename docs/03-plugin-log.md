# 03 — Plugin só de log (Fase 3)

Confiança: **observado** (medido nesta máquina) / **[hipótese]**. Endereços valem só para o `game.exe` de SHA-1 `68cd30df…` (`00-descoberta.md`).

## 3.1 Hooks de câmera e Present (#17)

`src/shvr/` gera `shvr.asi` (x86, CRT estático, MinHook 1.3.4), carregado pelo Ultimate ASI Loader v10.1.3 como `dinput8.dll`. Não altera o comportamento do jogo: só conta chamadas e escreve `shvr.log` na pasta do jogo, com um resumo a cada 10 s.

```
scripts\build.bat
powershell -ExecutionPolicy Bypass -File scripts\install.ps1              (instala)
powershell -ExecutionPolicy Bypass -File scripts\install.ps1 -Uninstall   (remove)
```

### Câmera no `game.exe` — análise estática (REA/Ghidra)

Convenção própria do compilador: a câmera chega em **EAX**. Os detours preservam todos os registradores.

| Endereço | Nome dado | Leitura |
|---|---|---|
| `0x4F35B0` | CamSet | aplica um transform 3x4 (ponteiro em EDX) na câmera: grava em `+0xEC`, monta matriz 4x4 em `+0x15C`, recalcula a projeção se o FOV mudou. Chamadores: `0x4F3A1A`, `0x4F41D0`, `0x4F4D6A`, `0x4F4DE7` |
| `0x4F4DE0` | CamApply | chama CamSet com o transform em `+0x8C`; chamado pelo render (`0x4AC553`) |
| `0x4AC3B0` | RenderScene | render para textura / reflexo [hipótese]; **0 chamadas** em gameplay (abaixo) |
| `0x4F4BF0` | — | câmera espelhada (reflexo), com plano de corte oblíquo (`D3DXPlaneFromPointNormal`/`Transform`) [hipótese] |
| `0x4F3FC0` | — | construtor da câmera: **nome em `+0x00`** (até 127 chars) |
| `0x4386F0` | — | init do vídeo: `LoadLibraryA("d3d9.dll")` + `Direct3DCreate9(32)`; `IDirect3D9*` em `+0xDB4` |

Campos da câmera (confirmados na 3.3): `+0x19C` projeção 4x4, `+0x220` FOV horizontal, `+0x224` razão usada na conversão do FOV (zerada a cada update).

### Direct3D 9 em execução — observado (menu)

- `Direct3DCreate9(32)` chamado de `0x4388A1` (confirma o fluxo da 0.2).
- `CreateDevice`: HAL, `behavior=0x150` (ver abaixo), 1920x1080, `fmt=22` (X8R8G8B8), 2 backbuffers, sem MSAA, `SwapEffect=1` (DISCARD), **tela cheia exclusiva**, depth `77` (D24X8), 75 Hz, `PresentationInterval=0` (DEFAULT, ou seja, com vsync). [hipótese] É o vsync que segura o jogo em 75 fps (0.5).
- O jogo apresenta por `IDirect3DDevice9::Present` (cerca de 75/s no menu); `IDirect3DSwapChain9::Present` não é chamado.
- `behavior=0x150` = `PUREDEVICE` (0x10) + `HARDWARE_VERTEXPROCESSING` (0x40) + `DISABLE_DRIVER_MANAGEMENT` (0x100). Consequências [hipótese, pela documentação do D3D9, para as Fases 4 e 5]:
  - device puro: consultas `Get*` de estado não são confiáveis; o mod precisa acompanhar o estado pelos hooks;
  - sem `MULTITHREADED`: a futura thread XR não pode usar o device do jogo sem sincronização própria;
  - sem `FPU_PRESERVE`: o D3D deixa a FPU x87 em precisão simples na thread do device.
- No menu: nenhuma chamada de CamSet, CamApply, RenderScene nem `SetVertexShaderConstantF`.

### Gameplay — observado (2026-12-15, sessão de ~80 s)

| Contador (por 10 s, a 75 fps) | Valor |
|---|---|
| `Device::Present` | 750 (menu e gameplay) |
| CamSet | 750 nos trechos cheios (**1 por quadro**); 260 a 680 em trechos de transição |
| CamApply, RenderScene | 0 |
| `SetTransform` VIEW / PROJECTION | cerca de 0,7 a 2,0 por quadro; WORLD nunca |
| `SetVertexShaderConstantF` | 5 mil a 37 mil chamadas por segundo |
| `Reset`, `SwapChain::Present` | 0 |

- Só uma câmera apareceu: nome `"default"`. O log registra apenas a **primeira** vez que vê cada câmera: o chamador `0x4F41D5` é o construtor (`0x4F3FC0`), não o caminho por quadro. [hipótese] É a câmera do jogador.
- [hipótese] O chamador por quadro é `0x4F3A1A`, dentro de `0x4F3780` (chamado de `0x4ACFD6` e `0x4B1B3B`, candidato a UpdateView): dos quatro chamadores de CamSet, é o que sobra (CamApply e o reflexo não dispararam). Confirmar na #18/#19 contando por endereço de retorno.
- CamApply (`0x4F4DE0`) e RenderScene (`0x4AC3B0`) não disparam nesta sessão: a cena normal **não** passa por eles. [hipótese] São o caminho de render para textura (reflexo); o caminho de render da cena principal ainda precisa ser achado.
- A engine usa vertex shaders **e** ainda chama `SetTransform` para VIEW/PROJECTION.
- Sem eventos de crash do `game.exe` no Windows; o processo encerrou. O `game.log` termina com o aviso "Not all sounds released", que já aparecia sem o mod.
- Não coberto: diálogo, inventário e cutscene (não se sabe se a sessão passou por eles).

Logs da sessão: `build/logs/shvr-sessao2.log` e `game-sessao2.log` (locais, fora do git).

## 3.2 Log por segundo (#18)

O `shvr.log` passou a ter, a cada segundo: linha `s:` (FPS, menor/maior tempo de quadro e contadores), `cam:` (último CamSet: posição, base, FOV e chamadores por endereço de retorno) e `d3d:` (FOV/aspecto da última PROJECTION em perspectiva e posição da última VIEW não identidade). Só log; o jogo não muda.

### Sessão de gameplay — observado (2026-12-15, ~100 s)

- **FPS:** 75 (média por segundo) no menu e em gameplay. Carregamento aparece como quadros de 2,3 s e 14,9 s.
- **Chamador por quadro:** `0x4F3A1F` (retorno da chamada em `0x4F3A1A`), 1 CamSet por quadro. O outro (`0x4F41D5`, construtor) apareceu uma vez. Confirma a [hipótese] da 3.1.
- **Uma só câmera** (`"default"`) na sessão.
- **FOV:** `+0x220` = 73,000 constante, em graus. A PROJECTION dá fovY 45,197° e aspecto 1,7778; `2·atan(tan(73°/2)·9/16)` = 45,20°. Logo `+0x220` é o **FOV horizontal**.
- `+0x224` = 0. Pelo decompile, o CamSet então usa -1 como alvo e, como `+0x220` é 73, chama a rotina de projeção `0x4F30E0` com -1 a cada quadro. O efeito desse -1 não foi analisado (#19).
- **Transform do CamSet (EDX):** 3x4, três linhas de base e depois a posição no mundo. Nos segundos sem PROJECTION em perspectiva, a posição da VIEW é igual à do CamSet.
- `SetTransform`: em parte do tempo, 2 VIEW + 2 PROJECTION por quadro e a última VIEW na origem; em outra, 1 VIEW na posição da câmera e nenhuma PROJECTION. [hipótese] O segundo par é o céu, desenhado só quando aparece.
- `CreateDevice` foi chamado duas vezes (início e durante o carregamento).
- CamApply, RenderScene, `Reset` e `SwapChain::Present`: 0.

### Engasgos de quadro

- Segundos com algum quadro > 25 ms: 35 de 65 em gameplay, 2 de 15 no menu. Muitos têm mínimo ~2 ms e máximo ~29 ms. Causa **não identificada**: não houve medição sem o mod.
- [relato] O usuário notou "lag" na imagem do olho esquerdo e ficou um pouco enjoado. O plugin não desenha nada nem separa olhos. A sessão foi vista pelo Virtual Desktop no Quest 2, então os tempos de quadro acima foram medidos com o streaming ligado. [hipótese] O atraso em um olho vem do streaming ou do headset.

### Para a #19

Eixos, mão e escala não foram analisados.

[relato] A sessão teve diálogo e cutscene; o inventário não foi aberto. Os horários não foram anotados. Como houve uma só câmera, um só chamador por quadro e FOV constante a sessão inteira, diálogo e cutscene usaram a mesma câmera e o mesmo FOV. Candidatos a troca de plano, não confirmados [hipótese]: salto de posição em 19:57:26–28 e um segundo sem CamSet em 19:58:19.

Logs: `build/logs/shvr-sessao3.log` e `game-sessao3.log` (locais, fora do git).

## 3.3 Câmera do jogador (#19)

### Análise estática (REA/Ghidra)

| Endereço | Leitura |
|---|---|
| `0x4F3780` | update da câmera (câmera e ponteiro de tempo na pilha): escolhe a fonte do transform, chama CamSet (retorno `0x4F3A1F`) |
| `0x4B1B00` | por quadro: chama `0x4F3780` para cada câmera de uma lista, se o modo permitir (tabela `0x65E774`) |
| `0x4ACE40` | o outro chamador de `0x4F3780`: render de screenshot para textura |
| `0x621320` | troca o modo de câmera do jogo ("Can't set game camera mode to invalid value") |
| `0x7DA1B8` | modo de câmera atual; nomes na tabela `0x7A3194` |
| `0x7DA1AC` | flags; com o bit `0x10` (blender de câmera ativo) o modo efetivo é `Player` (11) |
| `0x65BF5C` | tabela modo → fonte do transform; camera`+0x3CC` troca a fonte (10 = segue o modo) |

| Modo | 0 Observer | 1 Game | 2 Dialog | 3 DialogCursor | 4 Fixed | 5 Movie | 6 Stillframe | 7 Editor | 8 EditorFly | 9 2d | 10 3d | 11 Player |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Fonte | 2 | 4 | 4 | 4 | 6 | 0 | 1 | 1 | 2 | 7 | 8 | 5 |

| Fonte | De onde vem o transform |
|---|---|
| 0, 1 | mantém o anterior (camera`+0xEC`) |
| 4 | `0x411220`: **controller do personagem principal** ("Can't get main controller: Set main character first") |
| 5 | `0x4F2140`: blender de animações de câmera [hipótese: cutscenes] |
| 8 | `0x4ED6E0`: câmeras automáticas por área (3ª pessoa, ver sessão abaixo) |

- **Câmera do jogador:** a única câmera atualizada por quadro (chamador `0x4F3A1F`), no modo `Game` (fonte 4). Diálogo usa a mesma fonte, o que bate com a sessão da 3.2. O nome no início da struct não serve de identificador: nas sessões da 3.1 e 3.2 saiu `"default"`, na da 3.3 saiu vazio (observado).
- **Controller** = `*(*(0x7DA290)+0x14)`: `+0x00` deslocamento local (**não** é a posição no mundo: ficou em 0,0,0), `+0x0C` avanço ao longo da direção, `+0x3C` rotação (quaternion), `+0x58` altura dos olhos. O `0x411220` monta (0, `+0x58`, 0) + `+0x00` e passa o resultado ao componente do personagem (`*(personagem+0x4C4)`, método `+0x7C`), que [hipótese] o leva para o mundo.
- **`+0x224` e o -1 (pendência da 3.2):** o update zera `+0x224`; o CamSet passa -1 e `0x4F30E0` troca pelo FOV padrão (`0x4F3010`: config `camera`, senão 73). Se é igual a `+0x220`, nada muda. Sem efeito por quadro.
- **Projeção:** a própria (camera`+0x19C`, montada em `0x4F3440`) tem `_34 = -1`; `0x7D3D90` = far e `0x7D3D94` = near.
- O `eyeHeight` lido em `0x4C48E0` é de um domo (céu), não do jogador.

### Log acrescentado

`jogo:` por segundo (modo, fonte, posição e altura dos olhos do controller, câmera menos controller); `modo:` no quadro em que o modo ou a fonte muda; `proj19c:` quando a projeção da câmera muda de forma; `_33/_34/_43` e a 3ª coluna da VIEW na linha `d3d:`; `MARK n` a cada F11.

### Sessão de gameplay — observado (2026-12-15, ~2 min, na tela)

| Item | Resultado |
|---|---|
| Câmera do jogador | modo `Game`(1), fonte 4, 1 CamSet por quadro |
| Eixos | `linha0` = direita, `linha1` = cima, `linha2` = **trás**; a câmera olha para `-linha2` |
| Mão | **direita**, Y para cima: `linha0 × linha1 = linha2` (erro máximo 0,0012); `_34 = -1` na projeção da câmera e na do `SetTransform` |
| Movimento | para a frente: cosseno com `-linha2` de 0,97 a 1,00; para a direita: com `linha0` de 0,97 a 1,00 |
| Escala | **1 unidade = 1 m**: olhos a 1,703 acima do deslocamento do personagem; andar a ~2,5 u/s |
| Projeção | near 0,1, far 1500, Z comum (`_33 = f/(n-f)`), FOV horizontal 73 |
| VIEW | nos segundos com uma só VIEW, a 3ª coluna é igual à `linha2` e a posição é a do CamSet |

Para o OpenXR: mesma convenção (mão direita, Y para cima, -Z para a frente, metros), com o transform da câmera sendo [hipótese] a pose direita/cima/trás + posição.

### Modos vistos na sessão

| Horário | Modo / fonte | Leitura |
|---|---|---|
| 20:13:46 | `Game` / 4 | gameplay |
| 20:14:38 a 20:14:43 | sem CamSet, ~75 quadros/s, modo ainda `Game` | [hipótese] tela 2D (inventário ou menu): o modo de câmera **não** basta para detectá-la |
| 20:14:46 a 20:14:56 | nenhum quadro (um quadro de 11,9 s) | [hipótese] carregamento ou janela sem foco |
| 20:15:15 a 20:15:19 | `Dialog` / 4, com 2,4 s de fonte 5 (blender ligado) | conversa; o blender move a câmera dentro do diálogo |
| 20:15:28 a 20:15:34 | `3d` / 8 | câmera parada em outro ponto [hipótese: 3ª pessoa ou câmera de área] |

- `+0x224` ficou 0 e o FOV 73 a sessão inteira, também com o blender ligado.
- As 8 marcas F11 desta sessão foram feitas fora de ordem; os passos foram refeitos na sessão seguinte.

**RenderScene (`0x4AC3B0`) disparou nesta sessão** (cerca de 1 por quadro em gameplay e diálogo, 6684 chamadas), ao contrário das sessões da 3.1 e 3.2. CamApply continua em 0. [hipótese] É render para textura (reflexo) que depende da área; importa para o estéreo (Fase 5).

Logs: `build/logs/shvr-sessao4.log` e `game-sessao4.log` (locais, fora do git).

### Sessão dos modos de tela — observado (2026-12-15, ~2,5 min)

Roteiro com um F11 antes de cada passo. A coluna "passo" é o roteiro pedido ao usuário (linhas 5 e 6 corrigidas por ele); só as linhas 1 e 5 aparecem de forma inequívoca no log.

| F11 | Passo | O que o log mostra |
|---|---|---|
| 1 | 3ª pessoa e volta | modo `3d` / fonte 8 por 11 s; câmera parada em pontos fixos, que saltam quando o personagem anda; volta a `Game` / 4 |
| 2 | inventário [hipótese] | ~2 s sem CamSet com ~75 quadros/s; modo continua `Game` |
| 3 | mapa ou diário [hipótese] | trechos de 3 s, 5 s e 16 s sem CamSet; modo continua `Game`; 1 s de `3d` no meio |
| 4 | examinar objeto [hipótese] | nenhuma troca de modo nem trecho sem CamSet (só o personagem andando) |
| 5 | conversa com cutscene [relato] | `Dialog` / 4, depois fonte 5 (blender) por ~7 s, e volta a `Game` |
| 6 | documentos [relato] | dois trechos curtos sem CamSet; modo continua `Game` |

- **3ª pessoa é o modo `3d`** (câmeras automáticas por área). Em 1ª pessoa o modo é `Game`.
- [relato] A cutscene veio junto da conversa (marca 5). Na sessão, ela usou o modo `Dialog` com o blender (fonte 5); não se viu o modo `Player` nem `Movie`. Outras cutscenes podem usar outros modos [hipótese].
- ~~Telas 2D não trocam o modo de câmera.~~ **Corrigido na 5.1** (`05-cabeca-estereo.md`): trocam para `Stillframe` (6); o log antigo só lia o modo dentro do CamSet, que não roda nelas. Nelas o `Present` segue a ~75/s e CamSet e RenderScene ficam em 0. [hipótese] Serve para o mod escolher o painel (Fase 5).
- Houve também trechos sem nenhum quadro (de 3 a 7 s), [hipótese] janela sem foco.

Logs: `build/logs/shvr-sessao5.log` e `game-sessao5.log` (locais, fora do git).

