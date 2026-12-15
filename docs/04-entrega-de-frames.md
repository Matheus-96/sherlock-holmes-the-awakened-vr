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

### No headset — **não testado**

Roteiro (Virtual Desktop conectado, `Mode=2`, F11 antes de cada passo):

1. Abrir o jogo e olhar para a frente no menu. A imagem do jogo deve aparecer numa tela plana no headset. F10 reposiciona.
2. Conferir se cores e brilho parecem iguais aos do monitor.
3. Carregar um save e andar por ~1 min.
4. Abrir o inventário e fechar.
5. Sair pelo menu do jogo e conferir no Gerenciador de Tarefas se o `game.exe` sumiu.

Se nada aparecer no headset, repetir o passo 1 com `TestColor=1`: tela laranja indica que a entrega funciona e a falha está na captura.

A medir no log: formato do swapchain, custo da ponte com a cópia, taxa do headset, período dos quadros XR, `Present` diferente de `S_OK` (perda do device em tela cheia exclusiva) e o encerramento (`xrDestroySession`/`xrDestroyInstance`).

Fica para a #21: painel curvo, gamma e taxa (72 Hz).
