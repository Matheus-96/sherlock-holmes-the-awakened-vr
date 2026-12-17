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
| `ator+0x4E0` | esqueleto, embutido no ator (o "animador", argumento de `0x4FEE80`) |
| `ator+0x6C0`, `+0x6C8` | partes da malha (passo `0x3DC`) e contagem; flags da parte em `+0xC` (bit `0x1` visível, `0x2` desenhada [hipótese]) |
| esqueleto `+0x34` | ordem de atualização (índices); contagem em `+0x48` |
| esqueleto `+0x40` | ossos, **ordenados por nome**, passo `0x1D8` (= `ator+0x520`) |
| esqueleto `+0x8C` | contagem parcial, usada quando o ator não está visível e não há `forçar` (o jogador sempre tem) |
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

A matriz em `+0x154` está no **espaço do modelo** (observado em tempo de execução, 2026-12-16; ver "Sessão em tempo de execução"). No código lido, `esqueleto+0xC` vai para a mistura (`0x503270`), e o osso sem pai recebe um só `0x43CA60`, sem multiplicação pelo ator.

Unidade: metros. `headmath.h` usa a mesma convenção do jogo e do OpenXR (mão direita, Y para cima, −Z à frente, metros), e o estéreo aprovado na #38 depende disso. As constantes vistas aqui concordam: limite de corte 0,25 e raio 0,2 (`05-cabeca-estereo.md`), 1,5/2,0/20 e o −0,3 de agachar em `0x4FC8E0`.

### Atualização do esqueleto: `0x4FEE80`

`0x4FEE80(esqueleto, tempo, parcial, forçar)`. Para cada osso na ordem de `+0x34`:

1. Mistura as camadas de animação em `+0x104` (`0x503270`); sem animação, copia a pose de ligação.
2. Controlador "olhar para" (`0x4FF460`), se o osso tem um.
3. Refaz a matriz no mundo: base = escala, `0x411420` (quaternion → base), `0x43CA60` com a posição, e `0x43CA60` com o pai.

- Nada roda sem ao menos um destes: `esqueleto+4` bit `0x10`, `ator+0x148` bit `0x40`, `ator+0x14C` bit `0x100`.
- Só atualiza **todos** os ossos se `ator+0x148` bit `0x8` (ou o argumento `forçar`, de `ator+0x148` bit `0x20000`). Senão atualiza 0 ou `esqueleto+0x8C` ossos, sempre os primeiros na ordem de atualização (`esqueleto+0x34`).
- Argumentos das três chamadas (observado nos bytes):
  - `0x4606D0` (`0x4609B2`): `forçar = (ator+0x148 & 0x20000) != 0`. O bit `0x20000` é o do **personagem principal** (`0x464170`, `Select main character`). Então o esqueleto do Sherlock é atualizado **inteiro** a cada passada, visível ou não. O primeiro argumento é `ator+0x4E0` por `lea`: o esqueleto mora dentro do ator. Com `forçar`, também rodam o controlador "olhar para" e a segunda camada de anim.
  - `0x461840` (`0x461A2D`): parcial = 1, forçar = 0 (criação).
  - `0x4641E0` (`0x464961`): parcial = 0, forçar = 0; só roda quando o bit `0x8` acaba de ligar.
- Em `0x4606D0`, antes da chamada `0x4609B2`, não há teste de visibilidade nem do bit `0x8` (observado na assembly). As saídas antes dela são: `ator+0x148` sem o bit `0x2` ou `ator+0x14C` sem o bit `0x10` (sai já no início), e um ramo com `+0x14C` bit `0x8` (pausa?) que pede o método `+0x34` do controlador.
- Os braços do Sherlock são animados com o corpo escondido (observado em tempo de execução, 2026-12-16): `0x4606D0` → `0x4FEE80` roda a cada quadro para o jogador em 1ª pessoa, com `forçar = 1` e `esqueleto+4` = `0x12`.
- `esqueleto+0x8C` não é escrito por nenhum `mov [reg+0x8C]` no código do esqueleto (`0x4FE000`–`0x506000`); o construtor `0x4FE460` também não o inicia. [hipótese] É o terceiro campo de um sub-objeto em `+0x84` (dono, flags `+0x88`, contagem) escrito por método próprio. Não importa para o jogador, que usa `forçar`.
- O ator é `*(esqueleto+0)`.
- Chamada por `0x4606D0` (atualização do ator, [hipótese] virtual: sem chamador direto), `0x461840` (criação do modelo) e `0x4641E0` (visibilidade; chama quando o bit `0x8` acaba de ligar).

### Visibilidade em 1ª pessoa (revisto em 2026-12-15)

A pista antiga (bits `0x400000`/`0x800000` de `ator+0x148` como chave da 1ª pessoa) **estava errada**. Detalhes em "Visibilidade e modo de câmera", abaixo.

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

## Arquivos do Sherlock no `game.pak` (leitura dos dados, 2026-12-15)

Tudo nesta seção vem da leitura de `000\game.pak`. Nada do jogo foi copiado para o repositório. Os nomes dos campos são nossos.

### Formato do `game.pak` (observado)

- É uma sequência de 4576 blocos, cada um `[u8 1][u32 tamanho comprimido][u32 tamanho original][zlib]`. Os blocos não trazem nome. Sobram 3 bytes no fim do arquivo.
- O diretório é o bloco nº 4574, de 186 760 bytes. Cada entrada é `[u16 n][nome][u32 offset do bloco no pak][u32 tamanho do bloco com os 9 bytes de cabeçalho]`, seguida de campos que não lemos (há um FILETIME de 2011).
- As entradas vêm agrupadas por extensão. O marcador do grupo (`.grid`, `.ani4@levels`, `.ani4@shared`, `.mh4`, `.mx4`, `.fh4`, `.fx4`, `.effect`, `.ms4`, `.lua`, `.dlg`, `.ptxt4`, `.quest`, `.amap`…) vem **depois** das entradas do grupo.
- Arquivos do Sherlock:

| Arquivo | Bloco | Tamanho | Conteúdo |
|---|---|---|---|
| `chr_sherlock.mh4` | 1122 | 40 236 | hierarquia: partes, materiais, ossos, pose de ligação |
| `chr_sherlock.mx4` | 2356 | 336 291 | malhas (vértices com pesos, índices) |
| `chr_sherlock.fh4` / `.fx4` | 3367 / 3574 | 168 / 8 | colisão: uma cápsula (`capsule01`) |
| `chr_sherlock.amap` | 4191 | 7 217 | mapa de animações do gameplay |
| `sherlock.*.ani4` | 644–717 | 15–461 KB | 74 animações |
| `fonar.mh4` / `item_torch.mh4` | 1198 / 1563 | 1 636 / 1 857 | lanterna e tocha na mão |

### Partes da malha (observado)

`chr_sherlock.mh4` e `.mx4` têm 12 partes, nesta ordem. Cada parte começa com o marcador `A8 0F 19 81` e o nome:

| Parte | Vértices | Triângulos | Textura |
|---|---|---|---|
| `chr_sherlock_body` | 2138 | 3276 | `chr_sherlockbody` |
| `chr_sherlock_head` | 744 | 1363 | `chr_sherlockhead` |
| `top_hat`, `deerstalker_hat` | 156, 265 | 216, 442 | `chr_sherlock_hats` |
| `trubka` (cachimbo), `chr_sherlock_saber`, `hose`, `box`, `book`, `voice_cone`, `board`, `fonar` | 20–212 | | adereços |

- **Braços, mãos, tronco e pernas são uma parte só** (`chr_sherlock_body`), com um material e um vertex buffer. Não existe parte de mão. A cabeça e os chapéus são partes separadas.
- O campo depois das contagens vale `0x0D` em todas as partes com pele e `0x03` em `book` e `fonar`, que são rígidas. [hipótese] É o formato do vértice, não uma contagem de subconjuntos.
- [hipótese] Depois do marcador `82 A8 7B 38` vem um dword: vale 3 no corpo e na cabeça e 1 nos chapéus e adereços. Pode ser a origem das flags da parte em `parte+0xC` (bits `0x1`/`0x2`). Falta conferir no loader.
- Isolar as mãos, portanto, não sai de desligar uma parte. As opções são escala ou matriz nula nos ossos do tronco e das pernas, ou pesos por vértice (ver "Pele" abaixo).

### Esqueleto do corpo (observado)

Registro de nó no `.mh4`: `[u16 n][nome][u8 ordem][u8 pai+1][u8 0][u8 flags][34 floats]`.

- `ordem` é a ordem de atualização, em largura: `bip01` 0, `pelvis` 1, `spine` 2, coxas 3/4, `spine1` 5, panturrilhas 6/7, `spine2` 8, pés 9/11, `neck` 10, clavículas 12/14, dedos dos pés 13/15, braços 16/17, antebraços 18/19, mãos 20/21, dedos 22–51.
- `pai+1` indexa a lista ordenada por nome, a mesma ordem de `esqueleto+0x40`. O pai de `bip01` é o nó extra `root`, o 53º da lista.
- Os 34 floats:
  - `[0..11]`: 3x3 e posição da inversa da ligação;
  - `[12..23]`: a ligação no espaço da malha (3x3 transposta e posição);
  - `[24..33]`: a **pose local de 10 floats**: quaternion `(x, y, z, w)`, posição e escala. É o formato que `0x4FFFD0` lê em `osso_do_arquivo+0xE4`.
- Hierarquia do corpo: 52 ossos `bip01` e mais `root`.
  - Coluna: `bip01` → `pelvis` → `spine` → `spine1` → `spine2` → `neck`.
  - As coxas são filhas de `spine`, não de `pelvis` (padrão do Biped).
  - Braço: `neck` → `clavicle` → `upperarm` → `forearm` → `hand` → `finger0..4`, cada dedo com 3 falanges (`fingerN`, `fingerN1`, `fingerN2`). Não há osso na ponta do dedo.
  - `bip01 head` está na hierarquia da parte `chr_sherlock_head` (pai `neck`), não na do corpo.
- **Validação:** a cinemática direta das poses locais (Hamilton, vetor coluna, sem conjugar) dá posições que diferem da ligação no espaço da malha por uma constante, (+0,200, +0,798, 0), em todos os 51 ossos abaixo de `bip01`. Isso confirma ao mesmo tempo o formato do quaternion, os índices dos pais e que o espaço da malha é o do modelo deslocado.
- **Eixos do arquivo:** Y para cima, o personagem olha para **+X**, esquerda em −Z (`l` tem z negativo). O doc e o `headmath.h` usam −Z à frente. A rotação entre os dois fica no transform do ator; a IK não deve assumir os eixos do arquivo.
- Pose de ligação: em pé, com os pés em y = 0 e os braços **para a frente**, não em T. As mãos ficam a 1,23 m de altura e 0,35 m à frente da coluna.

Medidas, em metros (unidade do arquivo):

| Medida | Valor |
|---|---|
| `bip01`/`pelvis` acima do chão | 0,969 |
| `neck` | 1,535 |
| `bip01 head` (cabeça), cinemática direta | 1,587 |
| topo da cabeça (vértices da parte `head`) | ≈ 1,79 |
| ombro (`upperarm`) | 1,449 de altura, ±0,184 de lado |
| clavícula (`neck` → `upperarm`) | 0,155 |
| **braço** (`upperarm` → `forearm`) | **0,239** |
| **antebraço** (`forearm` → `hand`) | **0,256** |
| mão → base do dedo médio (`finger2`) | 0,092 |
| falanges do médio | 0,041 e 0,025 |
| **mão → ponta dos dedos** (vértice mais distante com peso nos dedos) | **0,173** (0,169 ao longo do eixo do antebraço) |
| coxa, canela | 0,437, 0,437 |

O braço inteiro (ombro → pulso) mede 0,495 m. [hipótese] Os olhos ficam perto de 1,68 m; a sonda mede com a câmera.

### Pele (observado)

- Vértice no `.mx4`: 64 bytes:
  - posição (3), normal (3), uv (2), tangente (3);
  - 4 índices de osso (`u8`) e 4 pesos (`float`).
- Índice de osso = `ordem − 1`, ou seja, a lista em ordem de atualização sem `bip01`. São 51 ossos com peso no total, dedos inclusos.
- Vértices com peso principal na mão ou nos dedos: 362 no lado esquerdo e 380 no direito, de 2138.
- O tronco usa `pelvis`/`spine`/`spine1`/`spine2`/`neck`, que são ancestrais das clavículas. Por isso escala zero na pose local de `spine2` leva os braços junto.
- Para esconder o tronco sem perder os braços: anular só a **matriz final** desses ossos, depois de `0x4FEE80` e antes da paleta (`0x45E0C0`). As coxas podem levar escala zero na pose local, porque nenhum braço depende delas. [hipótese] Não testado.

### Cabeça e luz do jogador (observado)

- A parte `chr_sherlock_head` tem os ossos da coluna, `bip01 head` e ossos de rosto (`cheekl`, `eyelblink`, `lipsu`…, e `jaw` nas animações).
- O primeiro objeto do `chr_sherlock.mh4` é uma luz, `shadow_omni_light`, presa a `bip01 head`, com cor (0,765, 0,765, 0,765).
- [hipótese] É uma luz pontual que segue o osso da cabeça. Em VR ela vai com a cabeça do corpo, não com a do headset.

### Animações (observado)

- O `chr_sherlock.amap` lista o conjunto do gameplay: `stay_2d`, `turn_l_2d`, `turn_r_2d`, `blending_2d`, `run_2d`, `walk_2d`, `take_floor_2d`, `take_table_2d`, `take_up_2d`, `open_door_2d`, `knock` e `face`.
- Depois vem a mesma lista com o nome terminado em `_`. [hipótese] O sufixo do item segurado (`fonar`, `item_torch`) é acrescentado ali.
- Não há conjunto próprio de 1ª pessoa. O sufixo `_2d` não diz se é 1ª ou 3ª pessoa.
- Formato `.ani4`:
  - cabeçalho `[u32 quadros][u32 0][u32 trilhas][u32 0]`;
  - por trilha, 10 canais `(u32 primeira chave, u32 última chave, u32 modo)` antes do nome, na ordem posição (3), quaternion (4), escala (3); depois `[u16 n][nome][s16 pai]`;
  - a última trilha é `root`, seguida da contagem e do vetor de floats.
- As trilhas são os 53 ossos (com `bip01 head`), `jaw` e `root`. A pose do quadro é a mesma pose local de 10 floats do `.mh4`, sem conversão.

#### Poses de mão para a 5.2

Medida usada: soma dos ângulos das duas falanges distais de cada dedo, em graus (polegar, indicador, médio, anelar, mínimo).

| Pose | Animação, lado, quadro | Dobra |
|---|---|---|
| aberta | `throw` R q42; `look_floor` L q380; `speak_moriarty` L q63 | [0, 0, 0, 0, 0] |
| apontando | `sherlock01_cutscene27` R q314 | [19, 20, 204, 206, 215] |
| apontando | `sherlock01_cutscene06` L q14 | [25, 23, 212, 216, 199] |
| punho | `look_floor` R q343 | [61, 206, 213, 203, 191] |
| punho | `take_up_2d_fonar` L q42 | [28, 200, 193, 197, 189] |
| repouso no gameplay | `stay_2d` q0 | [26, 102, 98, 93, 120] |
| pegada da lanterna | `stay_2d_fonar` R (constante) | [26, 177, 171, 175, 167] |

As poses existem nos dados do jogo, inclusive "apontando". [hipótese] A 5.2 pode copiar as 15 poses locais de dedo de cada mão desses quadros para uma tabela no mod e escrevê-las nos ossos `finger*`. Os eixos locais são os do esqueleto do jogo, sem conversão. Os scripts de leitura ficaram fora do repositório.

### Lanterna

- As variantes `*_2d_fonar` e `*_2d_item_torch` só mudam a mão direita, que fica fechada na pegada. Todas são `_2d`, do modo P&C (`auto`): isso não diz nada sobre o modo `fps`, que é o que importa para o VR.
- `fonar.mh4` e `item_torch.mh4` (modelos à parte; [hipótese] itens de cena ou de inventário) têm um esqueleto próprio de dois ossos:
  - `bip01 r hand` como raiz;
  - `bip01 u misc3` como filho, a 0,0996 m da mão.
- [hipótese] O item se liga ao personagem pelo **nome** do osso (`bip01 r hand`). Isso combina com a mensagem `Can't link [%s] to [%s] bone`.
- Luz:
  - `fonar` só tem o efeito `bg_glow_fonar` (`chr.glow`) em `misc3`, sem luz própria no `.mh4`;
  - `item_torch` tem uma luz `shadow_omni_torch` em `misc3`, com cor (0,941, 0,808, 0,667), e o fogo `ostrov.fire_medium_objspace`;
  - a luz da lanterna do gameplay é a `shadow_omni_light` do jogador, ligada por script (`light_show`, abaixo).
- A parte `fonar` dentro do `chr_sherlock.mh4` está presa a `bip01 u misc2`, filho da mão **esquerda** a 0,187 m. É ela que o script mostra no gameplay (abaixo); `fonar.mh4` e `item_torch.mh4` são modelos à parte.
- Script da quest `baker` (observado):
  - com lanterna: `hands sherlock 1`, `element_show fonar sherlock`, `light_show sherlock sherlock.shadow_omni_light`, `anim [sherlock.stay_2d_fonar]`;
  - sem lanterna: `hands sherlock 0`, `element_hide fonar sherlock`.
  - Logo a lanterna do gameplay é a **parte `fonar` do próprio `chr_sherlock`**, ligada e desligada por `element_show`/`element_hide`, e a luz é `sherlock.shadow_omni_light` (no `.mh4`, ligada a `bip01 head`).
  - Conflito aberto: a parte `fonar` pende da mão **esquerda** (`misc2`), mas as anims `_fonar` fecham a mão **direita**. A sonda decide.

## Visibilidade e modo de câmera (Tarefa 2, 2026-12-15)

Endereços para o `game.exe` de SHA-1 `68CD30DF543A5003809605E7108E17E3594459DA`.

### Bits `0x400000`/`0x800000` de `ator+0x148` (observado)

- `0x462170` liga/desliga `0x400000` (byte `+0x14A` bit `0x40`) e loga `%s shadows receiver [%s]`: é o registro de **receptor de sombra** (`0x4EC310`/`0x4EC480`).
- `0x461450` (construtor do ator) liga `0x800000` quando o nome começa com `grid_` (`Registered path finding grid debug render object`).
- **Nenhum dos dois esconde o corpo em 1ª pessoa.**
- Outros escritores de `+0x14A`: `0x45FEF0`/`0x45FF60`/`0x461220`/`0x46DD20` (`0x10000`), `0x4622B0` (`0x200000`), `0x462FF0` (limpa `0x40000`), `0x464170` (`0x20000`), `0x4666E0`/`0x466DC0` (`0x100000`), `0x4B8D00` (`0x40000`), `0x6216C0` (limpa `0x20000`), `0x602260` (escrita de word).
- `0x464170(bool)` e `0x6216C0` ligam/limpam o bit `0x20000` e logam `Select main character [%s]`. Então `0x20000` marca o **personagem principal**. `0x460480` pula um bloco de movimento quando ele está ligado.

### `0x4641E0`, lógica exata (observado)

- Partes com `parte+0xC` bit `0x4` e câmera ativa: `flags |= 3`. Partes sem o bit `0x4`: `flags &= ~3` (escondidas). [hipótese] `0x4` é o bit "mostrada", que `element_show`/`element_hide` mexem.
- Depois, se `0x400000` (e não o bit 1): visível só com `*(ator+0x4C0)+0x140` bit `0x200`; senão, se `0x800000`: só com bit `0x800` da cena.
- Com `DAT_007DA1AC & 0x40`, a visibilidade por parte vem de `(câmera+0x3D4)->vtable[+8]`; senão, da tabela de células `*(cena+1000)[ator+0x140]`.
- O bit `0x8` de `+0x148` liga se alguma parte tem `0x2`, e isso dispara `0x4FEE80`.

### Flags globais de câmera (observado)

- `0x7DA1A8` é uma struct de câmera: `+4` (`0x7DA1AC`) são flags, `+0x10` (`0x7DA1B8`) é o modo (nomes em `0x7A3194`, a partir de `Observer`).
- Bit `0x10`: ligado por `0x4F1F90` e limpo por `0x4F2060`/`0x4F2140`/`0x4F4710`. Com ele o modo efetivo vira `0xB`. [hipótese] Caminho/sequência de câmera.
- Nomes dos modos (tabela `0x7A3194`, observado): 0 `Observer`, 1 `Game`, 2 `Dialog`, 3 `DialogCursor`, 4 `Fixed`, 5 `Movie`, 6 `Stillframe`, 7 `Editor`, 8 `EditorFly`, 9 `2d`, 10 `3d`, 11 `Player`. O bit `0x10` força o modo 11.
- Bit `0x40`: calculado em `0x6214D0` (`Set camera mode to [%s]. Now camera in [%s]`). É o bit que faz `0x4641E0` usar o teste de visibilidade da câmera (`+0x3D4` vtable `+8`) em vez da tabela de células. Regra (observado):
  - modo 6 (`Stillframe`) sem o bit `0x10`: desligado;
  - `0x665914[modo] != 0`: ligado. Só o modo 9 (`2d`) tem 1;
  - senão, `t = câmera_do_principal+0x3CC`; se `t == 10`, `t = 0x65BF5C[modo]` (dwords: 2,4,4,4,6,0,1,1,2,7,8,5); ligado se `0x66589C[t] != 0`. Só `t = 7` tem 1.
  - No modo `Game`, `t` padrão é 4, então o bit fica **desligado**. Ele liga no `2d` (P&C) ou se a câmera do personagem tiver `+0x3CC = 7`.
- **A hipótese "o bit `0x40` esconde o jogador em 1ª pessoa" caiu** (observado nas tabelas). No modo `Game` a visibilidade das partes vem da tabela de células `*(cena+1000)[ator+0x140]` e do bit `0x4` de cada parte.
- Bit `0x80000000`: só avisos de som no fim.

### Scripts Lua (observado)

- `quest_CameraMask_set` faz `world.camera_mask = arg1`, com valores `auto`, `default`, `analyzer`, `pp0`, `pp1`, `auto;default`. São máscaras de conjunto de câmeras do AutoCamera (`Set camera mask to [%s]`). **Não mexem na visibilidade do corpo.** A tabela em `0x772660` é só uma lista de nomes; `CameraMask_set` (`0x68B5C8`) é citado só em `0x7726A8`.
- `quest_hands` → `sys_core_anim_mode(chr,"item",v)` → `control:setItem(bool)`: troca o sufixo de anim de item.
- `switch.lua`: gameplay `fps` ↔ `auto` por `switch_gameplay()`, que roda `game_core_release`/`initialize`. Câmeras: fps → `World.Game`, auto → `World.Auto`, "2d" → `World.Sprite`, diálogo fps → `World.Dialog`. As anims `_2d` são do modo P&C (`auto`).
- `console.lua`: `console_GTA` põe `World.GTA` + `set_fps_offset(3)`; `console_Game` põe `World.Game` + `set_fps_offset(0)`; `showCh`/`hideCh` fazem `obj:show(0)`/`hide(0)`.
- `bayou.lua` (barco): `world:set_fps_pose(dx,dy,dz)` + `set_fps_offset(offset)` a partir de `data.characters.boat camera.*`.
- Nenhum Lua lido esconde o Sherlock em fps.
- `sys_core_MainCharacter` chama `world:setMainCharacter(name)` sem olhar o modo; `console.lua` usa `sys_core_MainCharacter("sherlock", ...)`. [hipótese forte] O binding é `0x621730` (`Main character without controller`), que chama `0x464170(1)` e liga o bit `0x20000`. Então o Sherlock tem `0x20000` em `fps` e em `auto`.
- O handler C++ de `set_fps_offset` (`0x68DC30`) não foi achado: a sequência luabind perto de `0x5D25C0` não casa nome e função da forma lida (`0x5D0F90`/`0x5D0FF0` dão em setters de lightset).

### Em aberto

Fechados pelas sessões em tempo de execução (seções seguintes):
- o esqueleto é animado em 1ª pessoa;
- o bit `0x4` das partes não esconde o corpo;
- o corpo não está só fora da tela;
- **o que esconde o corpo** é uma regra de `0x4641E0` para o personagem principal com `DAT_007DA1AC` bit `0x20`.

Segue aberto:

- O teste de `câmera+0x3D4` vtable `+8` só vale com o bit `0x40` (modo `2d`), então perdeu prioridade.
- Quem escreve `esqueleto+0x8C`; sem efeito no jogador.

## Sessão em tempo de execução (Frida, 2026-12-16)

Método: `game.exe` aberto com o `shvr.asi` da 5.2 já instalado (nada foi instalado nem compilado); Frida anexado ao processo só para ler memória e contar chamadas (hooks em `0x4FEE80` e `0x4606D0`, leitura a cada 2 s). Nenhum hook coincide com os da 5.2. O usuário jogou: andou e conversou em 1ª pessoa, olhou para baixo, trocou para 3ª pessoa e voltou (por volta de 07:57). Script e log ficam no scratchpad, fora do repositório.

### Esqueleto (observado)

- O esqueleto fica **dentro** do ator: a chamada em `0x4609B2` passa `lea edx, [edi+0x4E0]`. Ossos em `*(ator+0x520)` (= `esqueleto+0x40`), contagem em `ator+0x528` (= `esqueleto+0x48`): **67** em jogo, ordenados por nome: os 52 do corpo e `bip01`, 13 do rosto (`cheekl` … `lipsu`, `jaw`, `eye*`) e `root` no fim.
- `0x4FEE80` roda uma vez por `0x4606D0`, **a cada quadro** (cerca de 72 por segundo, igual ao fps do jogo), sempre com `forçar = 1`, em 1ª e em 3ª pessoa. `esqueleto+4` = `0x12` (bit `0x10` ligado). A rotação local da cabeça e a posição das mãos mudam entre leituras. **Os braços são animados em 1ª pessoa.**
- Com o jogo pausado (menu), `0x4FEE80` some por vários segundos; volta ao fechar o menu.
- A matriz `+0x154` do osso está **no espaço do modelo**, não no mundo: parado, `bip01 head` `+0x178` = (−0,019; 1,590; 0,007) e `bip01 r hand` = (0,019; 0,949; 0,224), com o ator em (26,6; −5,6; 16,3). Andando em 3ª pessoa, os valores continuam pequenos. Y para cima; as mãos ficam a ±0,22 m no eixo Z do modelo.
- `esqueleto+0x8C` = 3.

### Câmera (observado)

- `cena = *(ator+0x4C0)`; câmera ativa = `*(*(cena+0x3B8) + 4 * *(cena+0x3B0))` (índice 0 na sessão); posição em `+0x110`.
- Em 1ª pessoa a câmera fica **exatamente acima** da origem do ator: mesmo X e Z, 1,704 m acima. É 0,11 m acima da origem de `bip01 head` (1,59 m).
- Em 3ª pessoa: modo `3d` (10), `DAT_007DA1AC` = `0x0`, câmera a cerca de 3,3 m. Em 1ª pessoa: modo `Game` (1), `DAT_007DA1AC` = `0x20`. Na saída pelo menu, modo `Stillframe` (6).
- Câmera `+0x3CC` = 10 em `Game` e em `3d`, e 4 em `Stillframe`.

### Visibilidade (observado)

- **Olhando para baixo em 1ª pessoa não aparece corpo nenhum** (relato do usuário). O candidato "corpo visível, só fora da tela" caiu.
- Flags `+0xC` das partes: `body` = `0xEF` **em 1ª e em 3ª pessoa**. `head` e `top_hat` oscilam entre `0xED` e `0xEF` em 1ª pessoa, e ficam `0xEF` em 3ª. `deerstalker` e `trubka` `0x8`, as demais `0x0`. O candidato "bit `0x4` da parte" caiu: o corpo tem os mesmos bits nos dois modos.
- A entrada da tabela de células `*(cena+1000)[ator+0x140]` não muda entre os modos (índice 354).
- **`ator+0x148` muda com o modo:**

| Modo | `ator+0x148` | Bits que diferem |
|---|---|---|
| `Game` (1ª pessoa) | `0x13336E72` | `0x200`, `0x400`, `0x800` ligados; `0x4`, `0x8` desligados |
| `3d` (3ª pessoa) | `0x1333607E` | `0x4`, `0x8` ligados; `0x200`, `0x400`, `0x800` desligados |
| `Dialog` | `0x1233687E` | `0x4`, `0x8` e `0x800` ligados |

- Quem mexe nesses bits (busca por `byte ptr [reg+0x149]`, observado):
  - `0x200` é desligado em `0x4641E0` (`0x4645EE`, a visibilidade);
  - `0x400` é desligado em `0x460E40` (`0x460F4E`, a cadeia do skinning);
  - `0x800` é desligado em `0x4606D0` (`0x4609F4`, a atualização);
  - `0x100`/`0x200`/`0x400`/`0x800` são ligados juntos em `0x465360`, `0x4656B0`, `0x465790` e `0x4666E0`;
  - `0x4` e `0x8` são os que `0x4641E0` liga quando alguma parte tem os bits `0x1`/`0x2`.
- ~~[hipótese forte] `0x4641E0` e `0x460E40` não rodam para o Sherlock em 1ª pessoa~~ **caiu** na segunda sessão (abaixo): as duas rodam. Os bits `0x200`/`0x400`/`0x800` são ligados e limpos dentro do quadro, e a leitura a cada 2 s pega estados intermediários.
- `0x4641E0` tem dois chamadores diretos:
  - `0x465C00`, configuração única: liga `0x40700 | 0x4C` e roda uma vez;
  - `0x46A2E0`, virtual (vtable em `0x670308`): percorre uma lista de atores (`ECX+8`, contagem em `ECX+0x10`) e chama `0x4641E0` para cada um.

## Segunda sessão Frida: a regra que esconde o corpo (2026-12-16)

Mesmo método da primeira (Frida anexado, mod da 5.2 instalado, nada compilado). Scripts no scratchpad: leitura, depois dois testes que mudam o jogo, carregados só com aprovação do usuário e olhando a tela.

### Leitura (observado)

- Em 1ª pessoa, `0x4641E0` e `0x460E40` rodam para o Sherlock **duas vezes por quadro** (288 por 2 s, com 144 atualizações). Em `3d`, uma vez por quadro. `0x4641E0` devolve 1 em todas.
- Chamadores: `0x4641E0` só de `0x46A2FC` (o laço de `0x46A2E0`); `0x460E40` só de `0x4B4836`.
- O Sherlock está na lista de `0x46A2E0` em todas as passadas. Cerca de 151 listas distintas, com até 33 atores cada.
- Convenção de chamada: `0x4641E0` é `stdcall(ator)` com `ret 4`; o chamador também deixa o ator em ECX. `0x460E40` tem ECX = ator, termina com `ret 8` e só faz o skinning (`0x462FF0`) com `ator+0x148` bit `0x4` ligado (lido na assembly).

### A regra (observado no pseudocódigo de `0x4641E0`)

```
ator+0x148 &= ~0xC                          // apaga "visível"/"desenhado"
...
if ((DAT_007DA1AC & 0x40) == 0
    && (ator+0x148 & 0x20000)               // personagem principal
    && (DAT_007DA1AC & 0x10) == 0           // sem blender de câmera
    && (DAT_007DA1AC & 0x20) != 0) {        // 1ª pessoa: 0x20 em Game, 0x0 em 3d
  ator+0x148 |= 0x100;
  if (ator+0x4C4 && controlador->vtable[+4]() == 1) {
    ... laço nas partes (0x45D8E0) ...
    return 1;                               // sai sem religar 0x4/0x8: o corpo não é desenhado
  }
}
```

- `DAT_007DA1AC` bit `0x20` = câmera de 1ª pessoa (observado: `0x20` em `Game`, `0x0` em `3d`).
- [hipótese] O tipo 1 do controlador (`ator+0x4C4`, vtable `+4`) é o controlador `fps`.

### Testes que mudam o jogo (observado na tela pelo usuário)

1. **Mostrar o corpo** (`probe54b_force2.js`): só durante a chamada de `0x4641E0` para o Sherlock no modo `Game`, apagar o bit `0x20` de `DAT_007DA1AC` e devolvê-lo na saída. Resultado:
   - o corpo aparece em 1ª pessoa e acompanha o jogador ao andar;
   - `ator+0x148` passa a ter `0x4`/`0x8` (`…7E`), e o skinning roda;
   - o corpo gira com o yaw do ator (analógico direito), não com o olhar livre da câmera;
   - **não há animação de andar**: as mãos só balançam alguns centímetros (pose parada). O controlador `fps` não toca a animação de andar;
   - o corpo parece pequeno na tela. [hipótese] É o campo de visão da tela; a câmera está 1,70 m acima dos pés, a 0,11 m acima da origem de `bip01 head`. Rever no headset.
2. **Esconder a cabeça** (`probe54b_force3.js`): além do anterior, durante a mesma chamada, apagar o bit `0x4` da parte 1 (`chr_sherlock_head`) e devolvê-lo na saída. No segundo laço de `0x4641E0`, parte sem o bit `0x4` fica com `flags &= ~3` e não é desenhada. Resultado: **a cabeça some e o corpo continua**. Os chapéus já estavam sem o bit `0x4` (`0x8`).
- Nenhum aviso: `DAT_007DA1AC` não mudou durante as chamadas, e o jogo não travou.

### Consequências para a 5.4

- **Mostrar o corpo:** um hook em `0x4641E0` que apaga o bit `0x20` de `DAT_007DA1AC` só durante a chamada para o personagem principal. Alternativa: desviar o salto da condição acima. Nada mais é preciso: a visibilidade e o skinning normais fazem o resto.
- **Esconder a cabeça:** apagar o bit `0x4` da parte `chr_sherlock_head` só durante a mesma chamada.
- **Pernas:** sem animação de andar em `fps`. Decisão pendente: tocar a animação de andar do modo `3d`, esconder as pernas ou fazer IK nelas.
- **Braços:** a IK pode escrever nos ossos (espaço do modelo) entre `0x4FEE80` e o skinning de `0x460E40`. Os ossos já são atualizados a cada quadro.
- **Em aberto:**
  - ~~por que a visibilidade e o skinning rodam duas vezes por quadro em 1ª pessoa~~ **fechado** na terceira sessão: são as duas passadas do estéreo da 5.2;
  - a lanterna em `fps`: a parte `fonar` ficou `0x0` nesta sessão e na terceira, sem lanterna acesa. Espera um save com lanterna.

## Terceira sessão Frida: duas passadas, mãos e camadas (2026-12-16)

Mesmo método das anteriores (Frida anexado, build da 5.2 instalado, nada compilado nem instalado). Script só de leitura, no scratchpad. Duas aberturas:

- 08:29: curta, sem estéreo no `shvr.log`;
- 08:30: com o headset, `estereo: quadros=72 passada1/passada2` de 08:30:27 a 08:30:59.

O usuário jogou em 1ª pessoa, andou, olhou para as mãos, foi para 3ª pessoa e voltou. Sem lanterna.

### Duas chamadas por quadro = estéreo (observado)

- `0x4641E0` e `0x460E40` para o Sherlock no modo `Game`:
  - sem estéreo (08:29): **uma** vez por quadro (143 em 143 quadros);
  - com estéreo (08:30): **duas** (288 em 144 quadros).
- No modo `3d`: uma por quadro, porque o estéreo só existe na vista pela cabeça.
- Pilha (ACCURATE, só os retornos do `game.exe`):
  - visibilidade: `0x44667E` (dentro de `RenderContexts`, `0x446540`) → `0x46A2E0` → `0x4641E0`;
  - skinning: `0x4B4836` → `0x460E40`.
  - A 1ª e a 2ª chamada do quadro têm a mesma pilha: as duas vêm de dentro do desenho do quadro, uma por passada de `RenderFrame`. O backtrace não passou do `game.exe` (frames sem ponteiro de quadro), então o `shvr.asi` não aparece. O que prova a causa é a contagem: 1× sem estéreo, 2× com estéreo.
- **Consequência para a IK:**
  - o skinning (`0x460E40` → `0x47F6E0`, na CPU) roda **dentro** de cada passada de `RenderFrame`; [hipótese] depois da atualização do esqueleto (`0x4FEE80` não foi medido nesta sessão);
  - escrever os ossos (`+0x154`) no começo de `head::RenderFrame`, antes da primeira passada, vale para os dois olhos, e com a pose do controle mais fresca do quadro;
  - o skinning do Sherlock roda duas vezes por quadro em estéreo. O custo é de um personagem.

### Mãos e dedos em 1ª pessoa, sem lanterna (observado)

- Posição no espaço do modelo, em pé, parado ou andando (variação de 1–4 mm entre leituras):
  - `bip01 l hand` (0,002; 0,952; −0,213), `bip01 r hand` (0,019; 0,949; 0,224);
  - antebraços a 1,205 m de altura.
- Andando em `Game`, as mãos não se mexem além disso: confirma que o `fps` não toca a animação de andar.
- Dobra dos dedos, pela mesma medida da tabela "Poses de mão" (polegar … mínimo), oscilando com o idle:
  - esquerda de [8, 45, 54, 63, 74] a [11, 62, 87, 92, 88];
  - direita de [8, 45, 53, 63, 74] a [11, 62, 69, 86, 88].
  - Mão semiaberta, mais aberta que o `stay_2d` q0 da tabela.
- `bip01 u misc2` e `misc3` **não existem** no esqueleto do ator (67 ossos: os 52 do corpo e `bip01`, 13 do rosto, `root`).
- A parte `fonar` estava com flags `0x0`, LOD 0, sem ossos ligados (`LOD+0x138` = 0) e sem paleta. [hipótese] O modelo da parte só se liga quando `element_show` a mostra. A posição da lanterna fica para quando houver save com ela.

### Controlador e camadas (observado)

- `ator+0x4C4`: vtable `0x689D8C`, tipo 1 (o `mov eax, 1; ret` de vtable `+4`), **igual em `Game` e em `3d`**. Trocar a câmera para 3ª pessoa não troca o controlador.
- Nas leituras em `3d` as mãos ficaram na mesma posição do idle. [hipótese] Em `3d` o Sherlock também anda sem animação de andar, e a animação de andar é do gameplay `auto` (P&C, outro controlador), não da câmera `3d`. Falta o usuário confirmar se andou em 3ª pessoa nessa sessão e se viu a animação.
- Camadas em `Game` e em `3d`, sem mudança durante a sessão:
  - conjunto `esqueleto+0xC0`: 1 camada, ativa, peso 1, grupo 0;
  - conjunto `esqueleto+0x150`: 1 camada, ativa, peso 1, grupo 3 (o rosto).
- Pesos por grupo (`osso+0x1B4`, 5 floats):
  - todos os ossos do corpo, `bip01` e `root`: `[1,0,0,0,0]`, só o grupo 0;
  - rosto (`cheek*`, `eye*`): `[0,0,0,1,0]`;
  - `jaw` e `lips*`: `[1,0,0,1,0]`.
  - **Não há grupo só de pernas** nos dados do Sherlock. Os grupos 1, 2 e 4 não pesam em osso nenhum.
- Para a opção C (pernas animadas) por camada, o mod teria de escrever ele mesmo um grupo de pernas na tabela `+0x1B4` das coxas para baixo, e de criar ou reaproveitar uma camada tocando `walk_2d` nesse grupo. Criar camada é RE ainda não feita.

## Implementação: corpo em 1ª pessoa (`body.cpp`, 2026-12-16)

Código no branch; **não testado no jogo** (compilado, não instalado).

- Hook em `0x4641E0`, instalado só com `[Body] Show=1` no `shvr.ini` (padrão 0). Com a chave desligada o mod não toca esse endereço, e o Frida pode usá-lo.
- Prólogo conferido antes de hookar: `83 EC 70 53 55 8B 6C 24 7C 8B 85 48 01 00 00 56`, instruções inteiras sem endereço relativo (observado). Se não conferir: linha no log e o jogo segue sem o recurso.
- Convenção (observado na assembly):
  - o único argumento é o ator, na pilha (`ret 4`);
  - ECX não é lido antes de ser escrito;
  - EBX/EBP/ESI/EDI são preservados;
  - os chamadores (`0x46A2FC`, `0x465C00`) testam só AL. O detour é uma função `__stdcall` comum que devolve o EAX do original sem mexer.
- Regra, igual à do `probe54b_force3.js`. Só age para o ator com `+0x148` bit `0x20000`, no modo `Game` (`0x7DA1B8 == 1`), com `DAT_007DA1AC` bit `0x20` ligado:
  1. apaga o bit `0x20`;
  2. apaga o bit `0x4` das partes de `[Body] HideParts` (padrão `chr_sherlock_head`) que estão com ele;
  3. chama o original;
  4. devolve o bit `0x20` só se `DAT_007DA1AC` ainda tem o valor escrito (senão conta em `flags-mudaram`), e o bit `0x4` só das partes que ele mesmo apagou.
- A parte é achada **pelo nome**, como faz `element_hide`, e não pelo índice fixo 1 (observado):
  - `0x46D9D0` (`element_hide`) → `0x462480(EAX = ator, ECX = nome)` → `0x462580(índice, ator, 0)`;
  - modelo `*(ator+0x4BC)`; recurso em `+0xC`, carregado com `+0x90` bit `0x2`; objeto `*(modelo+0xC)`;
  - elementos em `objeto+0x40`, passo `0x420`, nome em `+0`, contagem em `+0x48`. Nomes em minúsculas (`0x462480` passa o nome por `_strlwr` antes de comparar);
  - o índice do elemento é o da parte: `0x462580` indexa `ator+0x6C0 + i*0x3DC` com ele. O bit `0x4` de `parte+0xC` é o que `element_show` liga e `element_hide` limpa.
  - O corpo só aparece se o **primeiro** nome de `HideParts` (a cabeça) foi achado no modelo do ator. A câmera fica 0,11 m acima do osso da cabeça, dentro da malha: corpo com cabeça seria pior que sem corpo. Com outro personagem principal (o Watson, [hipótese]) ou outro nome, o jogo fica como está e o log lista os nomes dos elementos para acertar `HideParts`.
- Log:
  - `corpo: ator … "nome" partes=N elementos=N; chr_sherlock_head=1` uma vez por ator ou modelo;
  - `corpo: chamadas=… mostrado=… partes-escondidas=… flags-mudaram=…` por segundo, com o modo `Game`.
- **Chapéus:** na primeira sessão Frida o `top_hat` estava com `0xED`/`0xEF` em 1ª pessoa (bit `0x4` ligado, desenhado); na segunda, os dois chapéus com `0x8`. Num save com chapéu, esconder só a cabeça deixa o chapéu na câmera. `HideParts` aceita a lista (`chr_sherlock_head,top_hat,deerstalker_hat`); o padrão fica só com a cabeça até o usuário decidir.

### Só os braços (`[Body] ArmsOnly=1`, decisão do usuário em 2026-12-16)

O usuário prefere esconder o corpo e manter só os braços.

**Testado com o headset em 2026-12-16 (08:40, `Show=1`, `ArmsOnly=1`, `KeepClavicles=1`): aprovado pelo usuário ("ficou ótimo").** No `shvr.log` (observado):

- `corpo: ator … "sherlock" partes=12 elementos=12; chr_sherlock_head=1`;
- `so os bracos: 27 ossos colapsados, 40 mantidos (clavicula mantida)`;
- em 1ª pessoa, por segundo: `chamadas=144 mostrado=144 … flags-mudaram=0 ossos-colapsados=1944`, isto é, 27 ossos × 72 quadros;
- o colapso acontece uma vez por quadro: o jogo não refez as matrizes entre as duas passadas;
- `flags-mudaram` ficou 0 em todas as 18 linhas.

- Ossos mantidos: `upperarm`, `forearm`, `hand`, `finger*` e, com `KeepClavicles=1` (padrão), as clavículas. `bip01` e `root` ficam como estão (sem vértices).
- Nos demais (pélvis, coluna, pescoço, cabeça, pernas, rosto), a base 3x3 da matriz `+0x154` vai a zero e a posição fica. Os vértices colapsam sobre a junta do próprio osso. Tronco, pernas e cabeça viram linhas sobre o esqueleto, com triângulos de área zero.
- Quando:
  - no começo do `RenderFrame`, antes da primeira passada (`body::BeginFrame` em `OnRenderFrame`), para o ator cujo corpo a visibilidade mostrou no quadro anterior, em `Game` com a câmera em 1ª pessoa. Vale para os dois olhos e não depende da ordem visibilidade/skinning dentro de cada passada;
  - de novo dentro da visibilidade (`0x4641E0`), depois do original, se o corpo vai ser desenhado (`+0x148` bit `0x4`). O colapso é idempotente: só guarda e zera os ossos cuja base não está zerada. Se o jogo refizer as matrizes no meio do quadro, colapsa de novo e guarda os valores novos. No primeiro quadro em 1ª pessoa é só esta chamada que age;
  - as matrizes guardadas voltam no fim do `RenderFrame` (`body::EndFrame`). A lógica do jogo (anexos, "olhar para", luz da cabeça) não vê a mudança. A luz `shadow_omni_light` usa a posição de `bip01 head`, que não muda.
- Ordem dentro do desenho, por isso o colapso no começo do quadro:
  - observado em `0x446540`: para cada contexto, o método `+0xC` (visibilidade, retorno `0x44667E` → `0x46A2E0`) roda antes do `+0x8` (desenho);
  - o skinning (`0x4B4836`) está em `0x4B4720`, chamado por `0x4B4390` e `0x4B4B40`. Ele percorre objetos e despacha pela vtable `+0x3C/+0x40/+0x44/+0x48`; não está claro se está dentro do `+0x8` do mesmo contexto;
  - observado na segunda sessão: o skinning rodou 2× por quadro também com o corpo **não** visível (`+0x148` sem `0x4`). Ele não depende da visibilidade e pode vir antes dela em alguma passada.
- [hipótese] `0x4FEE80` (atualização do esqueleto) não roda dentro do `RenderFrame`. Se rodar, a chamada dentro da visibilidade cobre o caso das passadas seguintes.
- Nenhum código do mod lê os ossos. [hipótese] Se o jogo ler a rotação de um osso colapsado durante o `RenderFrame` (a câmera em `fps`, a 0,11 m de `bip01 head`), ela sai zerada; testar se a vista fica torta ou deslocada.
- Risco:
  - vértices com peso dividido entre um osso mantido e um colapsado (ombro, axila) esticam até a junta colapsada;
  - com `KeepClavicles=1` aparecem pedaços do ombro;
  - com `0`, o topo do braço estica até a base do pescoço.
  - Julgar na tela.
- Sem o hook do `RenderFrame` (prólogo não confere), as matrizes não voltam no fim do quadro. O jogo as refaz na atualização seguinte, e o colapso para depois do primeiro quadro: aparece o corpo inteiro sem cabeça.

## IK de braço: medidas (2026-12-16)

### Eixos dos ossos no `chr_sherlock.mh4` (observado, leitura do `game.pak`)

Poses locais de 10 floats (quaternion, posição, escala 1):

| Osso | Posição local do osso no pai |
|---|---|
| `l/r upperarm` (na clavícula) | (0,1549; 0; 0) |
| `l/r forearm` | (0,2390; 0; 0) |
| `l/r hand` | (0,2560; 0; 0) |
| `finger2` (médio), na mão | (0,091; ±0,010; 0,012) |
| `finger0` (polegar), na mão | (0,033; ±0,035; −0,014) |

- O filho fica em **+X local** em toda a cadeia do braço.
- `forearm` gira em torno do **Y local** do braço: q = (0; 0,503; 0; −0,864), cerca de 60°. O cotovelo é uma dobradiça em Y, e o antebraço dobra para **+Z** do braço.
- Na mão, o polegar fica em **−Y** na esquerda e em **+Y** na direita. Pela cinemática das falanges, as pontas dos dedos médio e polegar descem para −Z: a **palma fica em −Z local** nas duas mãos.

### Quarta sessão Frida: transform do ator e eixos em tempo de execução (observado)

Método: o build da 5.4 instalado (`Show=1`, `ArmsOnly=1`), o jogo no monitor e o Frida anexado só para ler (`probe54d_read.js`, no scratchpad), com hook só em `0x4606D0`. Leitura a cada 1 s no modo `Game`, enquanto o usuário girava três vezes, uns 90° cada.

- **`ator+0x1E8` é o transform do ator**: 3 linhas unitárias e posição em `+0x20C`.
  - Exemplo: (0,100; 0; 0,995), (0; 1; 0), (−0,995; 0; 0,100), posição (−8,82; −2,04; 59,02).
  - A câmera estava 1,70 m acima, em y = −0,33.
- **Convenção de linha:** ponto do modelo `m` vai ao mundo como `pos + m.x·L0 + m.y·L1 + m.z·L2`.
  - Modelo +X = frente: a frente horizontal da câmera bateu com a linha 0, com cosseno de 0,90 a 1,00 nas leituras sem a cabeça inclinada. Com a coluna 0, o cosseno variava de −0,99 a 1.
  - Modelo +Z = direita: a linha 2 bateu com a direita da câmera.
  - As linhas formam uma base direita: L0 × L1 = L2.
- A câmera fica uns 0,11 m acima de `bip01 head` levada ao mundo pelas linhas (de 0,10 a 0,13 m com a cabeça reta), como em "Câmera".
- Ossos do braço, `+0x154`:
  - a linha 0 da base aponta para o filho, com cosseno 1,000 em `upperarm` e `forearm` e 0,987 em `hand` → `finger2`;
  - as linhas são unitárias e formam base direita;
  - a linha 1 (Y) de `upperarm` e de `forearm` é a mesma até a 3ª casa, a dobradiça do cotovelo;
  - distâncias: `upperarm` → `forearm` 0,239 e `forearm` → `hand` 0,256, iguais às do arquivo.
- Na mão direita em idle, a linha 2 (Z) = (0,611; 0,061; 0,789) no modelo. A palma (−Z) olha para dentro e para trás, contra a coxa, como um braço pendendo.
- O `upperarm` não se mexe com o idle; a mão esquerda varia 1–2 mm.
- Na leitura, a câmera trazia giro e inclinação da cabeça, que mudavam de uma leitura para a outra, embora o usuário jogasse no monitor. [hipótese] O headset estava ligado e se mexendo. Isso explica as leituras com cosseno abaixo de 0,9.

### Skinning: espaço da paleta (observado, assembly de `0x45E0C0`)

A paleta copia `osso+0x154` e a multiplica só pela matriz da malha (`[EBX+0xD4]`, uma por malha) e pela inversa da ligação (`+0x84`). A matriz do ator não entra. O vertex buffer fica no espaço do modelo, e o ator é aplicado no desenho. [hipótese] `[EBX+0xD4]` é o deslocamento malha → modelo, (+0,200; +0,798; 0).

## Implementação: IK de braço (`armik.h` e `body.cpp`, 2026-12-16)

Código no branch. Testes da matemática em `tools/iktest` (passam). **Testado e aprovado no headset em 2026-12-16** (ver "Segundo teste no headset").

- Chave `[Body] ArmIK=1`, só com `Show=1`. Padrão 0: com a chave desligada, nada muda.
- **Onde:** na matriz final `+0x154`, no `body::BeginFrame`, antes da 1ª passada, o mesmo ponto do colapso. Comparado com as outras linhas da tabela "Onde a IK pode escrever":
  - a pose local dentro de `0x4FEE80` pede hook no laço e usaria a pose do controle de antes do quadro;
  - chamar `0x462FF0` de novo é desnecessário, porque o skinning já roda dentro de cada passada.
- O colapso não mexe nos ossos do braço: `upperarm`, `forearm`, `hand` e `finger*` ficam fora de `g_collapse`.
- **Guardar e devolver:** a IK guarda as 36 matrizes que escreve (2 × braço, antebraço, mão e 15 dedos) e as devolve no `body::EndFrame`, separado do colapso. A lógica do jogo vê só a animação.
- **Visibilidade:** se a matriz da mão mudou desde a escrita (o jogo refez os ossos no meio do quadro), a IK roda de novo com o mesmo alvo. O log conta isso em `refeitos`. No 1º quadro em 1ª pessoa a IK não age.
- **Alvo:**
  - `head::HandPose` monta o grip no mundo do jogo: posição do jogo + yaw do jogo · `rel.p`, e orientação yaw ⊗ `rel.q`. É o mesmo instantâneo `g_head` que os olhos usam no quadro e a mesma conta de `headmath::Compose`;
  - o alvo vai ao espaço do modelo pelas linhas de `ator+0x1E8`. Se alguma linha não for unitária, a IK não age no quadro.
- **Mão a partir do grip:** grip do OpenXR com −Z ao longo do cabo, para o polegar, e X perpendicular à palma (na direita a palma olha para −X).
  - Com `HandPitchDeg` = 0: dedos (X da mão) = −Y do grip, palma (−Z) = −X do grip na direita e +X na esquerda.
  - `HandPitchDeg` (padrão 45) gira os dedos em direção a −Z do grip: [hipótese] o cabo do Touch cruza a palma na diagonal.
  - `WristOffsetCm` (padrão −6, 0, 3): onde fica o pulso (origem de `hand`) em relação ao centro do grip, nos eixos da mão: ao longo dos dedos, para o polegar, para o dorso. [hipótese] Valores a ajustar no headset.
- **Solução (`armik::Solve`):**
  - o ombro (`upperarm`) fica onde a animação o pôs, e os comprimentos vêm das matrizes;
  - alvo além do alcance (0,999 × 0,495 m) ou perto demais do ombro: o pulso para no limite, na direção do alvo, e o log conta `fora-do-alcance`;
  - o cotovelo vai para o lado do polo, no espaço do modelo (−0,2; −1; ±0,4): para baixo, um pouco para trás e para fora;
  - braço: X para o cotovelo, Z para onde o antebraço dobra, Y = dobradiça. Antebraço: X para o pulso, a mesma dobradiça. A mão recebe os eixos do alvo;
  - `ForearmTwist` (padrão 0,5): fração do giro da mão em torno do antebraço que o antebraço acompanha, medido em relação ao giro que a animação já tem. [hipótese] Reduz a torção do pulso; julgar no headset.
  - Dedos: cada descendente de `hand` (pai em `+0x1C8`) mantém a posição e os eixos relativos à mão animada (`armik::Rebase`). O idle dos dedos continua.
- **Ajuste sem reabrir o jogo:** com `ArmIK=1`, o mod confere a data do `shvr.ini` uma vez por segundo e relê `HandPitchDeg`, `WristOffsetCm`, `ForearmTwist` e `ArmIKTestCm` quando ela muda. O log `corpo: IK …` sai só quando um desses valores muda; a calibração do giro também grava no ini. `Show` e `ArmIK` só valem ao abrir.
- **Teste sem headset:** `ArmIKTestCm` > 0 põe grips falsos parados à frente da câmera do jogo: a essa distância, 20 cm para o lado, 35 cm abaixo, cabo para a frente. Um controle com pose tem prioridade.
- **Log:**
  - uma vez: `corpo: IK braco l/r: upperarm=… forearm=… hand=… dedos=15`;
  - por segundo: `ik: quadros=… maos=E/D fora-do-alcance=E/D refeitos=… falhas=…; mao direita (frente cima direita) a … m do ombro`.
- **Riscos [hipótese]:**
  - Os ombros ficam presos ao ator, que segue o yaw do jogo, não o da cabeça. Girar o tronco ou a cadeira sem girar no analógico leva o alvo para longe do ombro: braço esticado ou cruzando o peito. Tratado em "Corpo segue a cabeça em 6DoF".
  - O braço do usuário não tem o comprimento do do Sherlock (0,495 m do ombro ao pulso).
  - O ombro fica 0,26 m abaixo da câmera e 0,18 m para o lado. Inclinar o corpo move as mãos, mas não os ombros.
  - Sem a dobra dos dedos pelo gatilho ou grip: a mão fica no idle semiaberto. É assunto para a 5.2/5.4 seguinte.

### Primeiro teste no headset (2026-12-16, 09:04, observado)

Build com `ArmIK=1` e `ArmIKTestCm=40`. Os controles estavam rastreados e passaram por cima das mãos falsas.

- No `shvr.log`:
  - `IK braco l: upperarm=24 forearm=20 hand=21 dedos=15` e `IK braco r: upperarm=49 forearm=45 hand=46 dedos=15`. O pai em `+0x1C8` acha os 15 dedos de cada mão;
  - por segundo, `ik: quadros=70..73 maos=N/N fora-do-alcance=0/0 falhas=0`, com a mão direita a 0,27–0,37 m do ombro;
  - `refeitos=2` num segundo, e 0 nos demais: às vezes o jogo refaz os ossos no meio do quadro, e a IK escreve de novo.
- Relato do usuário: "está tudo bem, poderia ser um pouco maior". Os braços seguem os controles e os cotovelos dobram certo.
- **Defeito:** olhando para a frente, os braços somem; aparecem só olhando para baixo.

### Quinta sessão Frida: o culling do corpo (2026-12-16, 09:12, observado)

Script só de leitura (`probe54e_cull.js`, no scratchpad), com hook em `0x4418A0` ligado 100 ms a cada 2 s. O código foi lido no jogo aberto (`Instruction.parse`).

- Objeto de frustum em `câmera+0x3D4`, vtable `0x66CE90`. O método `+8` (`0x4418A0`, `thiscall`, `ret 4`) testa um volume e devolve AL = visível:
  - o tipo vem do método `+4` do volume;
  - tipo 1: esfera com centro em `+0x58` e raio em `+0x64`;
  - tipo 0: esfera com centro em `+0xF4` e raio em `+0x100`, depois uma caixa em `+4` (`0x440B90`).
- Dentro de `0x4641E0` (`0x464803`–`0x46489C`), para cada parte visível (`+0xC` bit `0x1`, sem o bit `0x1000`):
  - o LOD atual fica em `parte+0x10 + LOD*0x13C`, com o LOD em `parte+0x3D4`;
  - os pedaços (subsets) estão em `[LOD+0]`, contagem `[LOD+8]`, passo `0x1424`;
  - cada pedaço passa por `0x4F2C30` (alcance) e pelo frustum com o volume em `subset+0x131C`;
  - se passa e `subset+0x1215` tem o bit `0x1`, o pedaço ganha o bit `0x2` (desenhar), a parte ganha `+0xC` bit `0x2` e, depois do laço, o ator ganha `+0x148` bit `0x8`.
- O volume do corpo do Sherlock tem **raio 0**, no ponto (0; 0,973; 0) do modelo (a pélvis): 0 visível de 10 e 0 de 15, com a câmera olhando para a frente ou para cima. Só entra na vista quando o jogador olha para baixo o bastante para ver a pélvis.
- O volume é atualizado por `0x45D8E0`, pelo método `+0x14` do volume. [hipótese] Ele é transformado pela matriz de um osso (a pélvis), e o raio 0 vem do colapso do "Só os braços", que zera essa base.

### Correção: desenho forçado e escala (código, 2026-12-16)

- Na visibilidade, depois do original, para o Sherlock em 1ª pessoa com o corpo à mostra (`+0x148` bit `0x4`): os pedaços do LOD atual das partes visíveis com `subset+0x1215` bit `0x1` ganham o bit `0x2`; a parte ganha `+0xC` bit `0x2` e o ator `+0x148` bit `0x8`. É o mesmo que o jogo faz quando o teste de frustum passa.
  - A cabeça escondida fica de fora: o original limpa o bit `0x1` dela.
  - O log por segundo do corpo ganha `pedacos-forcados`.
- `[Body] ArmScale` (padrão 1,15, de 0,5 a 2), relido com o jogo aberto: multiplica os comprimentos do braço e do antebraço, as linhas das três matrizes e os dedos (eixos e distância à mão). O ombro fica no lugar, e o alcance cresce na mesma proporção.

### Segundo teste no headset (2026-12-16, 09:22, observado)

Build com o desenho forçado e `ArmScale=1.15` (`ArmIK=1`, `Show=1`, `ArmsOnly=1`, `KeepClavicles=1`). **Aprovado pelo usuário: "funcionou tudo bem".** Os braços aparecem olhando para a frente, e o tamanho com 1,15 ficou bom; 1,15 virou o padrão de `ArmScale`.

No `shvr.log`, observado:

- por segundo, `corpo: chamadas=144 mostrado=144 … flags-mudaram=0 ossos-colapsados=1944 pedacos-forcados=144`: o corpo tem um pedaço só, forçado nas duas passadas de cada quadro;
- 45 linhas `ik:` de 09:22:45 a 09:23:29, com `quadros=72 maos=72/72 refeitos=0 falhas=0`;
- a mão direita ficou de 0,18 a 0,57 m do ombro. `fora-do-alcance` só apareceu nos braços esticados (0,45–0,57 m; o alcance com 1,15 é 0,57 m) e no fim, com a mão a 1,20 m [hipótese: controle largado];
- nenhum `refeitos` nesta sessão. Na primeira houve 2 num segundo, então a refeitura na visibilidade fica.

Abertura sem headset (09:17): `xrGetSystem` → `XR_ERROR_FORM_FACTOR_UNAVAILABLE` e, logo depois, `ExitProcess(1)`, antes do menu. A abertura seguinte, com o headset conectado, foi normal. [hipótese] Não tem relação com a IK, porque o mod nem tinha passado do `CreateDevice`; fica para conferir se a saída se repete sem headset.

## Corpo segue a cabeça em 6DoF (`[Body] Follow`, 2026-12-16)

Relato do usuário: andando no quarto (room scale), o corpo não acompanha a câmera.

### Causa (observado no código)

- A câmera é `jogo + yaw do jogo · rel.p` (`headmath::Compose`), e as mãos, `jogo + yaw do jogo · mão.rel.p` (`head::HandPose`).
- O esqueleto fica preso ao ator (`ator+0x20C`), que só anda pelo analógico.
- Ao andar no quarto, a câmera e os alvos das mãos saem de cima do ator e os ombros ficam onde estavam: corpo para trás, braços esticados (`fora-do-alcance`).
- O giro também: virar o corpo no quarto sem o analógico deixa os ombros no yaw do jogo, o risco já listado em "Implementação: IK de braço".

### Correção (código; decisão do usuário: posição e giro juntos, com altura)

- Só no desenho, como o colapso e a IK. O ator, a colisão e a lógica do jogo não mudam.
- No `body::BeginFrame`, antes do colapso e da IK, todos os ossos (`+0x154`, contagem em `+0x528`) recebem um transform rígido do espaço do modelo, `armik::BodyFollow`:
  - **posição:** o corpo anda o quanto o pescoço andou. Pescoço = `rel.p + rel.q · NeckCm`, menos o mesmo ponto em repouso. Com o pescoço, inclinar só a cabeça (olhar as mãos) não leva os ombros para a frente;
  - **altura** (`FollowHeight=1`): o corpo desce ao agachar. Com `ArmsOnly=1` os pés afundando não aparecem, e os ombros ficam à mesma distância da câmera;
  - **giro do tronco:** segue o yaw da cabeça em relação ao do jogo, com zona morta `FollowYawDeg` (padrão 30°): só gira quando a cabeça passa disso. O pivô é o pescoço em repouso. Quando o corpo volta a aparecer, o tronco começa alinhado à cabeça;
  - o polo do cotovelo da IK gira junto com o tronco.
- Colapso e IK guardam as matrizes já movidas. No `EndFrame` tudo volta na ordem inversa: IK, colapso e, por último, os ossos originais do seguir.
- Na visibilidade, antes do colapso e da IK: se a posição de `bip01 pelvis` não é a escrita, o jogo refez o esqueleto no meio do quadro. O mod guarda os ossos novos e move de novo, e a IK refaz pelo teste da mão. [hipótese] O jogo refaz o esqueleto inteiro de uma vez (`0x4FEE80` percorre todos os ossos), então um sentinela basta.
- Chaves em `[Body]`, todas relidas com o jogo aberto, padrões no código (um `shvr.ini` instalado sem elas já segue a cabeça): `Follow=1`, `FollowHeight=1`, `FollowYawDeg=30` (−1 = tronco no yaw do jogo, 0 = gira junto), `NeckCm=0,-10,8` (direita, cima, trás; 0,0,0 = segue a câmera). [hipótese] Os valores do pescoço e da zona morta são chutes; ajustar no headset.
- Contas em `tools/iktest` (casos 9 e 10, passam): passo à frente e ao lado, agachar com e sem altura, inclinar só a cabeça, giro de 90° levando o ombro direito para a frente, zona morta.
- Log por segundo: `seguir: quadros=… refeitos=… corpo (frente cima direita) cm, tronco … graus, cabeca … graus`. O deslocamento é o da origem do modelo; com o tronco girado ele inclui o giro em torno do pescoço.
- **O que esperar no teste [hipótese]:** dar um passo com as mãos perto do corpo mantém a mão direita a 0,2–0,4 m do ombro no `ik:`, sem `fora-do-alcance`. Antes, um passo levava a distância além de 0,57 m.
- Fora desta correção: andar no quarto não move o Sherlock no jogo (colisão, gatilhos, alcance de interação). A câmera atravessa paredes como antes.

### Teste no headset (2026-12-16, 09:39, observado)

Build `c4f3660` com os padrões (`Follow=1`, `FollowHeight=1`, `FollowYawDeg=30`, `NeckCm=0,-10,8`). **Aprovado pelo usuário: "funcionou bem".**

No `shvr.log`, 41 linhas `seguir:` de 09:39:56 a 09:40:36:

- **`refeitos=0` em todas:** o jogo não refez o esqueleto no meio do quadro nesta sessão, e o sentinela único não foi posto à prova;
- o corpo andou até 67 cm à frente, 49 cm para a direita e 20 cm para baixo;
- o tronco foi até 70° com a cabeça a 85°, e voltou ao centro seguindo a zona morta: tronco 42° com a cabeça a 14–16°, depois 22° com a cabeça a 3–12°;
- `ik:` com a mão direita de 0,19 a 0,46 m do ombro durante os passos e giros, e `fora-do-alcance=0`;
- `fora-do-alcance` só em 3 segundos seguidos (09:40:20–22, até 0,56 m). Desde 09:40:16 o alvo da mão direita ficou parado em (0,64; 1,38; 0,33), e a partir de 09:40:24 nada mais mudou nem no corpo nem na cabeça. [hipótese] Os controles e o headset foram largados no fim do teste.

## Pernas em `fps`: opções (Tarefa 3, 2026-12-16)

No modo `fps` o corpo aparece parado: o controlador `fps` não toca a animação de andar (observado na tela na segunda sessão Frida). O que o jogo oferece (estática):

- Animações: o `chr_sherlock.amap` só tem o conjunto `_2d` (`stay`, `walk`, `run`, `turn_l/r`, `blending`), que o modo `auto`/`3d` toca. Não há anim própria de 1ª pessoa (observado nos dados).
- Animador do personagem: `CharacterAnimator` com estados `AC_STANCE`, `AC_MOVEMENT`, `AC_DIRECTION`, `AC_ACTION` e `AC_LOOK` (mensagens `invalid animation state AC_…`, `0x67D690`…). Também tem log próprio (`character_animator_log`, `Character [%s] animator : (%s)->(%s)`). As regras de animação vêm de arquivos `.amap`/regras (`AnimCtrlRulesManager`). [hipótese] O modo `auto` anda mudando `AC_MOVEMENT`; o `fps` não muda.
- Passo do `fps`: `0x5898B0` lê `fps_walk_step_length` (1,0), `fps_run_step_length` (1,5) e `fps_crouch_step_length` (0,5) da seção `character` da configuração (observado; padrões entre parênteses). [hipótese] É a cadência do balanço da câmera ou dos passos em `fps`.
- Fábrica de controladores: `0x580FF0`, tipos 0–6. Os tipos 1 e 5 têm o mesmo tamanho (`0x20C`), com vtables `0x68972C` e `0x689704`; o tipo 6 é o barco (`BoatAnimator`). [hipótese] Esses objetos guardam a configuração serializada (o método `+4` lê de um `DataStream`), não o controlador do ator. O controlador em `ator+0x4C4` e o tipo que ele devolve (1 em `fps`) a sonda lê nos dois modos.

| Opção | Como | Custo | Risco |
|---|---|---|---|
| A. Deixar como está | pernas paradas, em pé, deslizando com o ator | nenhum | estranho ao olhar para baixo andando |
| B. Esconder as pernas | nos 8 ossos (coxas, canelas, pés, dedos dos pés), depois de `0x4FEE80` e antes do primeiro `0x460E40`, zerar a base 3x3 da matriz `+0x154` e pôr na posição a da própria coxa do lado (`+0x178`, o quadril). A perna colapsa no quadril. Zerar a matriz inteira levaria os vértices à origem do modelo, no chão, e esticaria triângulos da pélvis até lá. Escrever a pose local depois do laço não adianta: a próxima atualização remistura `+0x104`. As coxas são filhas de `spine`, nenhum braço depende delas | baixo | vértices com peso dividido entre `pelvis` e coxa ficam deformados; o quadril fica cortado |
| C. Tocar a anim de andar do `3d` | pôr o animador no estado de andar enquanto o ator se move. Precisa achar o setter de `AC_MOVEMENT` e quem o chama no modo `auto`, ou trocar o controlador (o `switch_gameplay` do Lua refaz o núcleo do jogo, pesado). Variante mais barata, se os dados permitirem: uma camada com `walk_2d` cujo grupo só pesa nas pernas (ver "Camadas de animação") | médio a alto (mais RE) | a anim pode trazer root motion e brigar com o movimento do `fps`; ajustar a velocidade da anim à do ator; os braços passam a balançar com a anim (a IK sobrescreve) |
| D. IK nas pernas | ciclo de passo procedural (pés plantados, passo pelo deslocamento do ator, IK de 2 ossos coxa/canela, o mesmo código da IK de braço) | alto | parece mecânico se o ciclo for simples |

Decisão do usuário. B e D escrevem nos ossos entre a atualização (`0x4FEE80`) e o skinning, que roda dentro de cada passada de `RenderFrame` (terceira sessão). O começo de `head::RenderFrame` serve aos dois olhos.

### Camadas de animação do esqueleto (observado na assembly de `0x4FEE80` e `0x503270`)

- Para cada osso, `0x4FEE80` chama `0x503270(conjunto, osso+0x104, esqueleto+0xC, osso+0x12C, índice, osso+0x1B4, flags)` duas vezes:
  - primeiro com o conjunto `esqueleto+0xC0`;
  - depois com `esqueleto+0x150`, só se o ator está visível (`+0x148` bit `0x4`) ou com `forçar`.
- Conjunto: lista de camadas em `+0x84`, contagem em `+0x8C`. O laço do início de `0x4FEE80` percorre os dois (passo `0x90`).
- Camada:
  - peso em `+0xC8`, ativa (byte) em `+0xCC`;
  - tempos (double) em `+0x100` e `+0x110`;
  - índice de grupo em `+0x128`.
- O peso efetivo no osso é `peso * osso+0x1B4[grupo]`: cada osso tem uma tabela de pesos por grupo (5 floats até `+0x1C8`, [hipótese] pelo tamanho). **O motor já tem máscara por osso.** [hipótese] É ela que deixa as anims de item (`*_fonar`) mexerem só na mão. [hipótese] Os grupos vêm do "Game animation bones map DB" (`.amap`).
- Flag `0x2` de `0x503270`: extrai o deslocamento da camada (root motion) para `esqueleto+0xC` e zera o da camada. Então as anims de andar podem trazer deslocamento próprio.
- Esqueleto `+0x8C` continua sendo a contagem parcial de ossos (`0x4FF14B`); a contagem de camadas é `+0x14C`/`+0x1DC`.
- Lido na terceira sessão Frida (acima): não existe grupo só de pernas; o corpo inteiro está no grupo 0.

## Sonda proposta (não construída; superada pelas sessões Frida, mantida como histórico)

Primeiro só log; as chaves B–D abaixo mudam o jogo e ficam desligadas até alguém apertar. **B caiu**: o corpo já tem o bit `0x4` em 1ª pessoa, sem aparecer.

- Hooks: `0x4FEE80` (entrada e saída), `0x460E40` (ECX = ator), RenderFrame (já existe). Filtrar o jogador: em `0x4FEE80` o ator é `*(esqueleto+0)`.
- Por quadro, ordem: atualização do esqueleto do jogador, skinning do jogador, RenderFrame. Quantas vezes cada um roda. Em cada `0x4FEE80`, o endereço de retorno (atualização `0x4606D0`, criação `0x461840` ou visibilidade `0x4641E0`) e se a chamada está dentro de RenderFrame: [hipótese] a visibilidade pode rodar por câmera, e então por passada do estéreo.
- Por segundo, com o modo (`Game`, `3d`, `Dialog`):
  - `ator+0x148` e `+0x14C` completos, `*(ator+0x4C0)+0x140`, quantos ossos foram atualizados, quantas partes visíveis;
  - posição de `bip01 head`, mãos, antebraços e braços em relação à câmera (`+0x110`), em metros, e se mudam entre quadros;
  - `bip01 head` `+0x178` ao lado de `ator+0x20C` e da câmera `+0x110`: decide se `+0x154` está no mundo ou no espaço do modelo.
- Uma vez por cena: nomes, pais e escala de ligação de todos os ossos do jogador, e nomes das partes da malha.
- Osso por nome: busca binária em `esqueleto+0x40` (como `0x4FFB40`) ou o método `+0x38` do modelo. O método `+0x34` dá a pose na convenção interna; `get_pose` troca e nega linhas depois.
- Por segundo, também: `DAT_007DA1AC` (bits `0x10`, `0x40`), `DAT_007DA1B8` (modo), `+0x3CC` da câmera do personagem principal, a entrada da tabela de células `*(cena+1000)[ator+0x140]`, e as flags `+0xC` de cada parte (`body`, `head`, chapéus, `fonar`), em `Game` e em 3ª pessoa. Só esse log já separa os três candidatos de "Em aberto": bit `0x4` da parte, célula, ou corpo visível mas fora da tela.
- Distância de `bip01 head` à câmera, e se o corpo cai atrás do near plane.
- Chaves (uma tecla cada, desligadas por padrão; só depois da #39):
  - B (a candidata que bate com o objetivo): forçar o bit `0x4` (e `flags |= 3`) só da parte `chr_sherlock_body`. Cabeça e chapéus ficam como estão.
  - C: forçar `+0x14C` bit `0x100`, que abre a porta de `0x4FEE80` sem anim nova. Os braços passam a se mexer?
  - D: com a lanterna na mão, logar posição da parte `fonar` e das duas mãos: de que lado ela está em `fps`.
  - (A, limpar o bit `0x40` de `DAT_007DA1AC`, saiu: o bit já está desligado no modo `Game`. Se voltar, lembrar que é global, vale para todos os atores, e `0x6214D0` o recalcula a cada troca de modo.)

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

- 2026-12-16: `Show=1` e `ArmIK=1` viraram o padrão do `shvr.ini` (braços aprovados no headset), para a primeira release.
