# 07 — Corpo do Sherlock, mãos e IK (#41, com a pendência de #39)

Confiança: **observado** (lido no código ou medido) / **[hipótese]**. Endereços valem só para o `game.exe` de SHA-1 `68cd30df…` (`00-descoberta.md`).

Escopo: a IK de braços é a #41 (5.4). A mesma base responde à pendência da #39 (5.2): "se o corpo do Sherlock é desenhado em 1ª pessoa e como isolar as mãos" (`06-controles.md`, 6.2, no branch da 5.2).

## Análise estática (REA/Ghidra, 2026-12-15)

Tudo nesta seção é leitura de código. Nada foi provado no jogo.

### Achar o jogador

| Endereço | Leitura |
|---|---|
| `0x43C970` | handle → slot do objeto. Handle em `[EAX]` (24 bits), tabela em `*(0x7DA258)+8`, slot = `tabela + (h−1)*4`; o objeto é `*slot` |
| `0x623F60` | "Can't get main character": cena atual → handle do personagem principal em `cena+0x3B4` |
| `0x621410` | mesma cena: `*(0x7DA260)` com lista em `+0x10`, contagem em `+0x18`, índice atual em `+0x1C` |
| `0x6243F0` | `get_pose(nome[:osso])`; `%camera%` devolve o transform da câmera ativa (`cena+0x3B8[cena+0x3B0]`, `+0xEC`) |

Caminho: `cenas = *0x7DA260` → `cena = obj(cenas+0x10 [cenas+0x1C])` → `ator = obj(cena+0x3B4)`. [hipótese] É o Sherlock em gameplay; a sonda confere pela distância da cabeça à câmera.

### Ator, esqueleto e osso

| Campo | Leitura |
|---|---|
| `ator+0x148`, `+0x14C` | flags. `0x4641E0` liga `+0x148` bit `0x4` se alguma parte tem o bit `0x1` e bit `0x8` se alguma tem o bit `0x2`; `+0x14C` bit `0x100` liga os dois direto |
| `ator+0x1E8` | [hipótese] transform 3x4 do ator, posição em `+0x20C` (`0x4606D0` copia 12 dwords de `+0x1E8`; `0x4FC8E0` subtrai `+0x20C..+0x214` de dois atores) |
| `ator+0x4C0` | [hipótese] a cena: tem o mesmo padrão de câmera ativa (`+0x3B0`/`+0x3B8`) |
| `ator+0x4C4` | componente do personagem (o mesmo do yaw do corpo, `05-cabeca-estereo.md`) |
| `ator+0x4E0` | esqueleto (o "animador", argumento de `0x4FEE80`) |
| `ator+0x6C0`, `+0x6C8` | partes da malha (passo `0x3DC`) e contagem; flags da parte em `+0xC` (bit `0x1` visível, `0x2` desenhada [hipótese]) |
| esqueleto `+0x34` | ordem de atualização (índices); contagem em `+0x48` |
| esqueleto `+0x40` | ossos, **ordenados por nome**, passo `0x1D8` (= `ator+0x520`) |
| esqueleto `+0x8C` | contagem parcial, usada quando o ator não está visível |
| esqueleto `+0xC` | transform da raiz (usado como pai dos ossos sem pai) |
| esqueleto `+0x4C`, `+0x58` | controladores por osso (passo `0x140`) e "olhar para" (passo `0x68`) |

Registro de osso (`0x1D8` bytes):

| Offset | Conteúdo |
|---|---|
| `+0x000` | nome (texto, minúsculas, `bip01 l hand`…) |
| `+0x100` | contagem de referências (malhas que usam o osso) |
| `+0x104` | pose local do quadro: quaternion (4), posição (3), escala (3) |
| `+0x12C` | pose local de ligação (mesmo formato) |
| `+0x154` | matriz no mundo 3x4: direita `+0x154`, cima `+0x160`, trás `+0x16C`, posição `+0x178` |
| `+0x1C8` | índice do pai (short; −1 = raiz) |
| `+0x1CA` | índice no controlador de esqueleto `+0x4C` (short) |
| `+0x1CC` | índice no controlador "olhar para" de esqueleto `+0x58` (short) |

O espaço da matriz em `+0x154` (mundo ou modelo) está em aberto. No código lido, `esqueleto+0xC` vai para a mistura (`0x503270`), e o osso sem pai recebe um só `0x43CA60`, sem multiplicação pelo ator. A sonda decide comparando a posição de `bip01 head` com `ator+0x20C` e com a câmera.

Unidade: metros. `headmath.h` usa a mesma convenção do jogo e do OpenXR (mão direita, Y para cima, −Z à frente, metros), e o estéreo aprovado na #38 depende disso. As constantes vistas aqui concordam: limite de corte 0,25 e raio 0,2 (`05-cabeca-estereo.md`), 1,5/2,0/20 e o −0,3 de agachar em `0x4FC8E0`.

### Atualização do esqueleto: `0x4FEE80`

`0x4FEE80(esqueleto, tempo, parcial, forçar)`. Para cada osso na ordem de `+0x34`:

1. Mistura as camadas de animação em `+0x104` (`0x503270`); sem animação, copia a pose de ligação.
2. Controlador "olhar para" (`0x4FF460`), se o osso tem um.
3. Refaz a matriz no mundo: base = escala, `0x411420` (quaternion → base), `0x43CA60` com a posição, e `0x43CA60` com o pai.

- Nada roda sem ao menos um destes: `esqueleto+4` bit `0x10`, `ator+0x148` bit `0x40`, `ator+0x14C` bit `0x100`.
- Só atualiza **todos** os ossos se `ator+0x148` bit `0x8` (ou o argumento `forçar`, de `ator+0x148` bit `0x20000`). Senão atualiza 0 ou `esqueleto+0x8C` ossos. [hipótese] Se o jogador não é visível em 1ª pessoa, os braços nem são animados.
- O ator é `*(esqueleto+0)`.
- Chamada por `0x4606D0` (atualização do ator, [hipótese] virtual: sem chamador direto), `0x461840` (criação do modelo) e `0x4641E0` (visibilidade; chama quando o bit `0x8` acaba de ligar).

### Visibilidade em 1ª pessoa (pista)

Em `0x4641E0`, atores com `ator+0x148` bit `0x400000` ou `0x800000` tiram a visibilidade das partes de `*(ator+0x4C0)+0x140`, bits `0x200` ou `0x800`. [hipótese] É a chave que esconde o corpo do jogador em 1ª pessoa. `CameraMask_set` está na mesma tabela de comandos de script que `hands`. Se esses bits trocam com a vista, forçá-los é o jeito mais barato de mostrar o corpo.

### Skinning: na CPU, `0x45E0C0` → `0x47F6E0`

- `0x45E0C0` monta a paleta: para cada osso da malha (lista própria em `malha+0x104`, passo `0x10C`, pose de ligação inversa em `+0x84`), copia `ator+0x520 + i*0x1D8 + 0x154` e multiplica duas vezes (`0x43CA60`). Resultado em `parte+0x130` (passo `0x30`). A ligação malha → esqueleto é por nome, em `parte+0x124`.
- `0x47F6E0` é **skinning na CPU**: para cada vértice, mistura até 4 ossos (pesos e índices por vértice) e grava posição e normal transformadas num vertex buffer travado. O `mBones` do shader (variável nº 29 de `0x4543E0`) não entra nesse caminho; [hipótese] serve a outros objetos.
- Cadeia: `0x460E40` ([hipótese] virtual: sem chamador direto; mesmas flags de `0x4606D0`) → `0x462FF0` → `0x45E0C0` → `0x47F6E0`.
- **Consequência:** o desenho lê o vertex buffer, não os ossos. Escrever nos ossos depois de `0x460E40` só aparece no skinning seguinte. Não há atalho de "remendar a paleta antes do desenho": a IK tem de estar nos ossos antes de `0x460E40`, ou o mod chama `0x462FF0` de novo para o jogador.
- Custo: o corpo do Sherlock é refeito na CPU a cada skinning. [hipótese] Refazer uma vez a mais por quadro é barato (um personagem).

### O que o jogo já tem e não é IK de braço

- `0x4FF460` + `0x4FFB40`: controlador "olhar para" por osso (cabeça e coluna dos NPCs), com limite de ângulo (`angle_limit`) e peso que cai com a distância do osso às mãos (`min_hands_distance`, `max_hands_distance`). Usa `bip01 l hand`/`r hand` só para essa distância.
- `0x4FCEA0` carrega esses parâmetros (com o balanço da câmera: `AmpX`, `PhaseX`, `head_AmpX`…) em globais `0x7D99C0`–`0x7D9A64` e `0x7D3FB8`–`0x7D3FC8`.
- `"hands"` (`0x68B5D8`) é um comando de script do personagem, na tabela em `0x772660` ao lado de `walk`, `run`, `turn`, `speak`, `crouch_lock` e `CameraMask_set`. Não é parte de malha.
- [hipótese] Não há IK de braço no motor: a IK é nossa, de 2 ossos, como no CoC.

### Onde a IK pode escrever (opções, nenhuma testada)

| Ponto | A favor | Contra |
|---|---|---|
| Pose local `+0x104` de braço, antebraço e mão, dentro do laço de `0x4FEE80` (hook em `0x503270` ou no fim de cada osso) | dedos e filhos seguem sozinhos | precisa da pose no mundo do pai já calculada; o laço é por ordem de `+0x34` |
| Matriz `+0x154` depois de `0x4FEE80`, refazendo os descendentes | um hook só, na saída | refazer os filhos à mão; tem de vir antes da paleta |
| Na entrada de `0x460E40` (ou de `0x462FF0`) | o skinning já sai com a IK; não depende de quantas vezes `0x4FEE80` rodou | depende de quando roda no quadro |
| Antes de RenderFrame, chamando `0x462FF0` de novo para o jogador | mão mais fresca (pose prevista do controle, como a cabeça) | um skinning a mais por quadro; precisa conferir que chamar fora de hora é seguro |

As duas passadas do estéreo desenham o mesmo vertex buffer se o skinning acontecer fora de RenderFrame.

"Só os braços": [hipótese] escala zero na pose local de cabeça, tronco e pernas esconde o resto (filhos herdam a escala). Alternativa: desligar partes da malha (`ator+0x6C0`), se o corpo for dividido em partes. O `game.pak` tem `chr_sherlock_body` e `chr_sherlock_head` separados (`01-escopo.md`).

### Fora do escopo, pista para a #39

`0x469B90` compara a posição da câmera (`+0x110`) com o raio de itens, ou usa o mouse em `*(0x7DA290)+8`, conforme a tabela de modo `0x65D2DC`. [hipótese] É uma pista para "qual objeto está sob o cursor".

## Sonda proposta (não construída)

Só log. O jogo não muda.

- Hooks: `0x4FEE80` (entrada e saída), `0x460E40` (ECX = ator), RenderFrame (já existe). Filtrar o jogador: em `0x4FEE80` o ator é `*(esqueleto+0)`.
- Por quadro, ordem: atualização do esqueleto do jogador, skinning do jogador, RenderFrame. Quantas vezes cada um roda. Em cada `0x4FEE80`, o endereço de retorno (atualização `0x4606D0`, criação `0x461840` ou visibilidade `0x4641E0`) e se a chamada está dentro de RenderFrame: [hipótese] a visibilidade pode rodar por câmera, e então por passada do estéreo.
- Por segundo, com o modo (`Game`, `3d`, `Dialog`):
  - `ator+0x148` e `+0x14C` completos, `*(ator+0x4C0)+0x140`, quantos ossos foram atualizados, quantas partes visíveis;
  - posição de `bip01 head`, mãos, antebraços e braços em relação à câmera (`+0x110`), em metros, e se mudam entre quadros;
  - `bip01 head` `+0x178` ao lado de `ator+0x20C` e da câmera `+0x110`: decide se `+0x154` está no mundo ou no espaço do modelo.
- Uma vez por cena: nomes, pais e escala de ligação de todos os ossos do jogador, e nomes das partes da malha.
- Osso por nome: busca binária em `esqueleto+0x40` (como `0x4FFB40`) ou o método `+0x38` do modelo. O método `+0x34` dá a pose na convenção interna; `get_pose` troca e nega linhas depois.

### O que ela responde

1. O corpo do jogador existe e é animado em 1ª pessoa? É desenhado? Quais flags mudam entre 1ª e 3ª pessoa?
2. Quais ossos existem (dedos inclusos) e qual a hierarquia do braço.
3. Em que ordem rodam atualização, skinning e render: decide onde a IK escreve.
4. Espaço da matriz dos ossos e tamanho do braço em metros.

### Roteiro (na tela, sem headset)

1. Carregar um save, ficar parado 5 s, `F11`.
2. Andar 5 s, `F11`.
3. Trocar para 3ª pessoa, ficar parado, `F11`; voltar para 1ª.
4. Uma conversa, `F11`.
5. Sair pelo menu.

Instalação: o `shvr.asi` é um só na pasta do jogo, e a sessão de 5.2 usa outro build. Ordem a combinar com o usuário.
