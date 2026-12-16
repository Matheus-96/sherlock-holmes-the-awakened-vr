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

## 4.2 Tela de cinema (#21)

Estado: **testada no headset** (ver o fim desta seção).

### O que mudou

| Item | Como ficou |
|---|---|
| Caminho de cópia `separado` (padrão) | a thread do jogo copia o estágio para uma textura D3D12 nossa; a thread XR leva essa textura ao swapchain. A thread do jogo não chama o OpenXR |
| Caminho `direto` (o da 4.1) | mantido para comparar no headset; `F8` alterna |
| Painel | curvo (`XR_KHR_composition_layer_cylinder`) por padrão; `F7` alterna com o plano |
| Taxa | pede 72 Hz se o runtime anunciar; registra a lista de taxas e as mudanças. Nas lições do CoC o pedido sozinho não mudou a taxa |
| Gamma | registra cada mudança da rampa. Nenhum passe de gamma |
| Tempos | a cada 375 quadros, média/máximo por etapa (`stretch`, `unwrap`, `lock`, `acquire`, `waitimg`, `fence`, `submit`, `release`, `return`) |
| Espera do swapchain expirada | pula o quadro; antes desligava a ponte |

Chaves novas em `[XR]` (o padrão vale mesmo num `shvr.ini` antigo): `Curved=1`, `CurveKey=118`, `Decouple=1`, `PathKey=119`, `RefreshRate=72` (0 = não pedir), `Roundtrip=1` (só com `Mode=1`: 0 = sem `unwrap`/`return` por quadro).

[hipótese] O custo medido na 4.1 (15 a 27 ms) vem de a thread do jogo esperar o headset no caminho `direto`.

### Engasgos no menu, sem headset — observado (2026-12-15)

Uma execução de ~40 s por linha. "Segundo ruim" = segundo com algum quadro > 25 ms, ignorando os 8 primeiros.

| Configuração | Segundos ruins |
|---|---|
| D3D9 comum (`Mode=2` sem headset) | 0 de 32 |
| 9On12, `direto` | 10 de 32 |
| 9On12, `separado` | 12 de 32 e 9 de 32 |
| 9On12, sem `unwrap`/`return` (`Roundtrip=0`) | 13 de 32 e 11 de 32 |

- Os engasgos continuam sem `unwrap`/`return` e sem cópia D3D12: não vêm deles. [hipótese] Vêm do próprio D3D9On12 (o `StretchRect` para o estágio ainda rodava).
- Média de 74 fps em todas; máximo de ~29,6 ms.
- Ida e volta por quadro em média 0,5 a 0,6 ms nos dois caminhos.
- A primeira execução `direto` parou de apresentar após ~10 s (0 fps até o fim, 3 `CreateDevice`) e precisou ser encerrada à força. A repetição com a mesma configuração foi normal. Causa **não identificada**; [hipótese] perda de foco em tela cheia.
- As outras seis execuções saíram com código 0.
- As duas anomalias de encerramento até aqui (esta e o `0xC0000409` da 4.1) vieram depois de `CreateDevice` repetido.

Logs: `build/logs/shvr-4.2-*.log` (locais, fora do git).

### Roteiro no headset

`F11` antes de cada passo (marca o log).

1. No app Virtual Desktop, escolher 72 fps antes de conectar.
2. Abrir o jogo e olhar o menu por ~20 s.
3. Carregar um save e andar ~1 min. Fluido? Se não aparecer imagem em ~10 s, ou ela congelar, apertar `F8` (caminho da 4.1); se ainda assim nada, `F7`.
4. `F8` (caminho `direto`), andar ~30 s, `F8` de novo. Dá para notar a diferença?
5. `F7` (plano), olhar, `F7` de novo. Qual é melhor?
6. Mudar o brilho (gamma) nas opções do jogo e ver se a imagem no headset muda (`setup.ini`: `gamma`, de -1 a 1).
7. Comparar cor e brilho com o monitor; julgar tamanho, distância e conforto.
8. Sair pelo menu do jogo.

**Se o headset ficar parado mesmo com `F8`** (a thread XR pode ter saído), fechar o jogo e acrescentar ao fim do `shvr.ini` da pasta do jogo:

```
Decouple=0
Curved=0
RefreshRate=0
```

No `setup.ini` do jogo, `F7` e `F8` só aparecem como `f7_0`/`f8_0`, sem ação nomeada — observado. [hipótese] Não colidem. Se colidirem, acrescentar `CurveKey=<código>` ou `PathKey=<código>` ao `shvr.ini`.

### No headset — observado (2026-12-15, Quest 2 + Virtual Desktop, ~1,5 min)

[relato] "Está ótimo". Sem comentário separado sobre cor, brilho ou conforto; não houve marcas F11.

| Item | Valor |
|---|---|
| Taxa | o runtime anunciou só 72 Hz; sessão a 72 Hz |
| Custo da ponte, `separado` (thread do jogo) | média de 0,56 a 0,88 ms por quadro (4.1: 14,6 a 26,8 ms) |
| Cópia na thread XR | média de 0,04 a 0,16 ms; máximo 8,6 ms |
| FPS do jogo em gameplay | 75 estável; as quedas coincidem com carga e com a pausa abaixo |
| Painel curvo e plano | os dois alternaram por `F7` sem falha |
| Rampa de gamma | os valores registrados são sempre os da rampa linear |
| Saída | `ExitProcess(0)`, `xrDestroySession` = 0, `xrDestroyInstance` = 0; nenhum `game.exe` depois |

- O caminho `direto` foi ligado várias vezes, sempre por poucos segundos, e não fechou nenhuma janela de 375 quadros: **o custo dele a 72 Hz não foi medido**. O FPS por segundo continuou em ~75 nesses trechos, então a [hipótese] sobre a origem do custo da 4.1 (espera pelo headset) segue sem confirmação; a 4.1 rodou a 60 Hz.
- De 21:04:15 a 21:04:37 o jogo não apresentou quadros (0 fps), com a thread XR ativa; depois voltou sozinho. [hipótese] Perda de foco.
- Não se sabe se o ajuste de brilho do jogo foi mexido nesta sessão.
- O jogo a 75 fps num headset a 72 Hz repete ou descarta cerca de 3 quadros por segundo. Fica registrado, sem correção.

Log: `build/logs/shvr-4.2-headset.log` (local, fora do git).
