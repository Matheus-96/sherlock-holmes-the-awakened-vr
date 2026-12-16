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
- `0x4F3440` monta a projeção em `+0x19C` a cada CamSet. Com `+0x21C` ≠ 1 ela apenas copia a matriz de `+0x3D8`. [hipótese] Serve para impor a projeção assimétrica de cada olho.
- Depois do CamSet, `0x4F3780` ainda chama `0x4F3270` e `0x4F3D70` com a câmera. [hipótese] Planos de culling; se forem, precisam ser refeitos por olho.

## Orientação do jogador — análise estática

`0x411220` converte o quaternion em controller `+0x3C` na base da câmera (`0x411420`). [hipótese] Esse quaternion é o resultado de um interpolador por chaves (`0x4427D0`), então "corpo segue o yaw" pede escrever na origem dele, não no valor. A origem (mouse) ainda não foi achada.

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
