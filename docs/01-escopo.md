# 01 — Escopo (Fase 1)

Decisões do grill de escopo (#14), tomadas pelo usuário em 2026-12-15.
Confiança: **observado** / **[hipótese]**. O que não tem marca é decisão do usuário.

## Alvo

- Estéreo real com 6DoF; tela de cinema monoscópica como marco intermediário.
- Só 1ª pessoa (#13).
- Room-scale: andar no quarto move o personagem, o analógico também anda, a câmera para na parede. Sentado também funciona.
- Giro pelo analógico direito, suave ou em passos (snap), escolhido no ini.
- Hardware: Quest 2 + Virtual Desktop, 72 Hz no headset. A escolha do runtime é da #16.
- Jogo em inglês (`en.pak`); outros idiomas sem garantia. Rótulos do mod em inglês.

## Controles e mão

- Controles Touch bastam para terminar o jogo; teclado virtual no painel para puzzles de digitação. O teclado físico continua funcionando. Entram depois do estéreo aprovado.
- **Interação com a mão é requisito:** apontar/alcançar e apertar o grip aciona a interação normal do jogo, com o alcance do próprio jogo (um pouco folgado). Sem física de manipulação. Precisa de sonda para saber como o jogo escolhe o objeto sob o cursor.
- Decisão de 2026-12-15 (#39): **a interação com itens e portas é pela proximidade da mão**, medida pela pose do controle VR, e não pela mira da cabeça nem por um raio apontado. A proximidade só escolhe o objeto; **a interação só acontece com o grip apertado** (confirmado pelo usuário em 2026-12-16).
- **Mão visível é requisito:** ao menos flutuante, sem braço, com poses aberta, apontando e fechada. IK de braços não é requisito.
- Canhoto é requisito, com chave no ini.
- Modelo das mãos e braços: o do próprio Sherlock, usado em runtime (nenhum arquivo do jogo é distribuído). Só os braços se der; senão, o corpo inteiro. Os braços CC0 de `assets/fps-arms/` (ver `FONTE.md`) ficam de reserva.

## Telas, cenas e texto

- Diálogos e cutscenes: painel curvo por padrão; chave no ini liga estéreo nas cenas, para comparar no headset.
- Menus, inspeção, mapa e minigames: painel curvo, com o ponteiro do controle no lugar do mouse.
- HUD e legendas: camada própria desde o começo, com as legendas redesenhadas paradas no mundo.
- Decisões de 2026-12-16 (#40):
  - o ícone de ação (a mão) vai para perto do objeto escolhido, não fica no centro da vista;
  - as legendas seguem o estilo do coc-vr (rodada 15 do `docs/04-decisoes.md` de lá): texto lido do jogo e redesenhado pelo mod numa camada OpenXR própria, solta no mundo (~1,2 m à frente, ~20° abaixo do horizonte), que acompanha o andar na hora e o giro só depois de ~30°; fundo escuro semitransparente; a legenda original some no gameplay; ajustes no ini.
- Inventário: continua sendo o menu normal do jogo, no painel, como a pausa. Sem roda radial (decisão do grill da Fase 5, no lugar da decisão da Fase 1).

## Lanterna

- Alvo: a lanterna do próprio jogo presa à mão, nos trechos em que a história a dá.
- Lanterna livre (como no CoC) só como opção no ini, desligada por padrão, para não quebrar puzzles de escuridão.
- Vem depois de estéreo e controles, começando por sonda de iluminação.
- O `torch.obj` do CoC é do usuário e pode ser publicado.
- observado: os textos de `en.pak` citam "bulls-eye lantern", lanterna quebrada e tochas. [hipótese] A lanterna aparece só em trechos específicos; não se sabe se o jogador a segura na tela.

## Pronto da v1

Jogo inteiro, do começo ao fim, no headset, com estéreo, room-scale, controles Touch, mão com interação, painel para telas 2D e legendas. Lanterna e IK de braços não bloqueiam.

## Fase 5 (grill de 2026-12-15)

- Uma sub-issue da #6 por etapa: #38 cabeça e estéreo, #39 controles e mãos, #40 telas e legendas, #41 braços e lanterna.
- Cabeça e estéreo são uma entrega só; o modo mono serve apenas como teste interno.
- Jogo limitado a 72 fps por padrão, com chave no ini (o headset roda a 72 Hz).
- A vista é 6DoF e só a cabeça inclina. Teclado e mouse (só na horizontal) servem para testar até os controles Touch existirem; depois o mouse não é suportado no gameplay.
- "Para a frente" é para onde a cabeça olha, sem chave no ini.
- Engasgos do D3D9On12: [relato] o usuário baixou um pouco a resolução e resolveu, sem perda visível. Sem sonda. O último log mostra 1280x1024.
- Anomalias de encerramento (`04-entrega-de-frames.md`): sem issue.
- observado: o `game.pak` tem `chr_sherlock_body` e `chr_sherlock_head` separados, as variantes `colby`, `nurse` e `schwartz`, e esqueletos `bip01` com dedos. [hipótese] Um desses esqueletos é o do Sherlock. Não se sabe se o corpo é desenhado em 1ª pessoa.

## Depois da v1

- Publicação no GitHub só com código próprio e assets de licença livre, sem arquivo do jogo, com OK do usuário a cada release.
- Standalone (Quest 2) é um "talvez": só com o PC sólido, começando pela sonda de viabilidade no Winlator; não restringe decisões do PC.

## Regras

- Toda opção que reduz qualidade ou arrisca estabilidade tem chave no ini.
- Nenhuma fase começa sem autorização; só o usuário aprova; o agente pode fechar issues já encerradas.
