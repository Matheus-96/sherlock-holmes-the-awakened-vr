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

Campos da câmera [hipótese, a confirmar na #19]: `+0x19C` projeção 4x4, `+0x220` FOV atual, `+0x224` razão usada na conversão do FOV.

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
