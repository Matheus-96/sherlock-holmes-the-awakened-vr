# 04 — Rota de entrega de frames (Fase 4)

Confiança: **observado** (medido nesta máquina) / **[hipótese]** / [relato] (dito pelo usuário).

## 4.1 Sonda da rota (#20)

Rota: D3D9 do jogo → **D3D9On12** (device e fila D3D12 nossos, no adaptador que o runtime exige) → `UnwrapUnderlyingResource` → cópia D3D12 → swapchain OpenXR → **quad plano**. Adaptada do coc-vr; `Direct3DCreate9Ex` não é usado.

Código: `src/shvr/xr.cpp`. O XR inicia na primeira chamada de `Direct3DCreate9`; se algo falha (ex.: sem headset), o jogo segue em D3D9 comum.

### `shvr.ini` (na pasta do jogo)

| Chave `[XR]` | Padrão | Efeito |
|---|---|---|
| `Mode` | 2 | 0 = D3D9 comum, só log; 1 = 9On12 sem OpenXR; 2 = 9On12 + OpenXR |
| `TestColor` | 0 | 1 = envia laranja sólido no lugar da imagem do jogo |
| `ScreenWidthCm` / `ScreenDistCm` | 240 / 200 | tamanho e distância do quad |
| `RecenterKey` | 121 (F10) | reposiciona o quad à frente da cabeça |

### Sem headset — observado (2026-12-15, menu e abertura, sem interação)

| Teste | Resultado |
|---|---|
| `Mode=1` (9On12) | `QueryInterface(IDirect3DDevice9On12)` = `S_OK`; média de 75 fps, mas com engasgos (abaixo) |
| Ida e volta por quadro (estágio, unwrap, return), sem cópia para swapchain | 0,47 a 0,64 ms |
| Recurso desembrulhado | 1280x1024, DXGI 87 (`B8G8R8A8_UNORM`) |
| `CreateDevice` repetido (até 4 vezes numa execução) | estágio recriado a cada device; sem falha |
| `Mode=2` sem headset | `xrGetSystem` = `XR_ERROR_FORM_FACTOR_UNAVAILABLE`; instância destruída e jogo em D3D9 comum a 75 fps |
| `SetGammaRamp` | o jogo chama (flags 0x1); a rampa vista é a linear (`[128]` = 32896) |

- Nesta sessão o backbuffer saiu **1280x1024, `fmt=21`** (A8R8G8B8). Na 3.1 foi 1920x1080, `fmt=22` (X8R8G8B8). [hipótese] É a configuração de vídeo atual do jogo. O estágio é sempre A8R8G8B8, então os dois casos servem.
- **Engasgos com 9On12:** no menu, segundos cheios com algum quadro > 25 ms (até ~29,9 ms): **7 de 18** em `Mode=1` (sessão 6) contra **0 de 17** em D3D9 comum (`Mode=2` sem headset, sessão 7). Uma execução de cada; a média continua 75 fps. Causa não identificada: pode ser o 9On12 ou o nosso unwrap/return por quadro. Medir na #21, antes de julgar conforto no headset.
- **Saída:** a primeira execução (`Mode=1`, ~40 s, 4 `CreateDevice`, fechada 0,6 s depois do último) saiu com `0xC0000409` depois de `ExitProcess(0)`, sem evento no log do Windows. Não se repetiu em 7 execuções seguintes (20 e 40 s, `Mode` 0, 1 e 2; todas código 0), mas nenhuma delas recriou o device antes de fechar. Causa **não identificada**. [hipótese] Liberação dos objetos D3D12 globais no descarregamento da DLL.
- Formatos de swapchain do VDXR 32-bit, pelos logs do coc-vr nesta máquina (observado): `29 91 28 87 93 88 10 40 20 45 55`. O 91 (`B8G8R8A8_UNORM_SRGB`), que a sonda pede, está na lista.

Logs: `build/logs/shvr-sessao6-9on12.log`, `shvr-sessao7-semheadset.log` e `shvr-saida-*.log` (locais, fora do git).

### No headset — observado (2026-12-15, Quest 2 + Virtual Desktop, ~1 min)

[relato] "Rodou bem". O usuário não comentou cores, brilho nem conforto; não houve marcas F11.

| Item | Valor |
|---|---|
| Sessão | chegou ao estado 5 (FOCUSED); swapchain 1280x1024, formato 91, 3 imagens |
| Quadro XR | período médio 16,71 ms (**60 Hz**); 600 de 600 com imagem depois do início |
| **Custo da ponte** | **14,6 a 26,8 ms por quadro** (médias de 375 quadros), contra ~0,5 ms sem a cópia |
| **FPS do jogo** | em gameplay, quase sempre **30 a 60** (75 sem headset) |
| Saída | `ExitProcess(0)`, `xrDestroySession` = 0, `xrDestroyInstance` = 0; nenhum `game.exe` depois |

- A rota está provada: o quadro do jogo chega ao headset (critério de aceite da #20).
- O custo da cópia inviabiliza a rota como está. [hipótese] A thread do jogo espera a cada quadro: fence da cópia anterior, `xrWaitSwapchainImage` ou o lock dividido com o `xrEndFrame`. Medir cada espera em separado na #21.
- A taxa foi 60 Hz (na 2.1 foi 120 Hz; o alvo é 72). [hipótese] Segue o ajuste do app Virtual Desktop.

Log: `build/logs/shvr-sessao8-headset.log` (local, fora do git).

Fica para a #21: custo da ponte e FPS, engasgos, painel curvo, gamma e taxa (72 Hz).
