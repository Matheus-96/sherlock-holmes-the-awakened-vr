# Lições aprendidas — mod VR (PC) e port standalone (Quest 2)

Base: CoC Dark Corners of the Earth (GOG, exe x86 32-bit, D3D9, engine proprietária Headfirst). Destino: reaproveitar o método em **Sherlock Holmes: The Awakened (versão antiga)**.
Fonte: `docs/01..11`, em especial `07-diario.md` e `08-discovery.md`. Confiança: sem marca = observado neste projeto; **[hipótese]** = ainda não testado no Sherlock.

> Os endereços, offsets e hooks do CoC **não valem** para outro jogo. O que se reaproveita é o método, a ordem das etapas e as armadilhas.

---

## 1. Resumo da arquitetura que funcionou

**PC (PCVR via Virtual Desktop + Quest 2)**
- Plugin `.asi` (DLL x86) injetado pelo Ultimate ASI Loader, com MinHook. O exe nunca é alterado em disco.
- Câmera: hook após `UpdateView`, pose da cabeça compondo a view.
- Estéreo: re-render da cena **2× por quadro** (um olho por passada) reentrando na função que renderiza a cena, trocando VIEW/PROJ por olho.
- Entrega: D3D9 → **D3D9On12** → `UnwrapUnderlyingResource` → cópia D3D12 → swapchain OpenXR (runtime VDXR 32-bit). Thread OpenXR própria.
- Controles: Touch → injeção nas leituras DirectInput (teclado/mouse virtuais), mapeados para as ações da tabela de teclas do jogo.
- Extras: braços com IK, interação pela mão, lanterna com shader próprio, roda de armas, legendas 3D, corpo a corpo por gesto.

**Standalone (Quest 2 sem PC)**
- Fork do **Winlator** (Wine + Box64 + DXVK + Vortek) como app OpenXR imersivo.
- O mod roda dentro do Wine com `Backend=Bridge`: pose/olhos/botões chegam por TCP local (`127.0.0.1`) de uma DLL x86 até o lado Android.
- Imagem: o jogo desenha os dois olhos lado a lado numa janela; o app Android pega o `AHardwareBuffer` da janela (Vortek) e mostra um olho por metade, com pose do quadro correspondente.
- Resultado: ~36 fps com reprojeção, qualidade menor, jogável, capítulo 1 completo.

---

## 2. Ordem que funcionou (replicar)

1. **Sonda descartável** do runtime XR (cor diferente por olho + log de pose), *antes* de tocar no jogo.
2. **Plugin só de log**: hooks de câmera/Present, log por segundo (FPS, câmera, FOV). Descobrir qual câmera é a do jogador.
3. **Prova da rota de entrega de frames** (a maior incerteza técnica) com sondas (`ExProbe`).
4. **Tela de cinema** (monoscópica) → medir ponte, taxa, gamma.
5. **Cabeça controla a câmera** (rotação) → **corpo segue o yaw** → recentrar.
6. **Mapa de render** (análise estática + traço de eventos) → **estéreo real**.
7. **Controles** → **menus/cutscenes em painel curvo** → conforto.
8. Só então extras (braços, mãos, lanterna...). Cada extra: **sonda só de log → implementação → teste no headset → aprovação → commit**.
9. Port standalone em degraus (Q1 viabilidade → Q2 ponte mínima → Q3 estéreo+cabeça → Q4 controles → resto), **cada degrau só depois do anterior aprovado**.

Regra que economizou retrabalho: **nenhuma fase começa sem autorização; commit só depois de aprovado no headset**.

---

## 3. Dependências

### Ferramentas (PC)
| Item | Uso | Observação |
|---|---|---|
| Ghidra 12.2 + JDK 25 | RE estática | Anotações do Ghidra/REA **não persistem no Windows**: anote nomes/offsets num `.md` |
| REA (MCP) | decompilação, xrefs, strings | `inspect_pe_imports detail=complete` despeja saída enorme; usar `summary` |
| VS Build Tools + MSVC **x86** + CMake + Ninja | build do `.asi` | Nada no PATH: script `build.bat` |
| MinHook 1.3.4 | hooks inline | Sempre conferir os 16 bytes do prólogo antes de hookar |
| OpenXR SDK/loader 32-bit | runtime | Runtime precisa ser 32-bit (VDXR trouxe o dele) |
| `fxc` | compilar/inspecionar shaders offline | `fxc /dumpbin` ajudou a ver registradores |
| Python + `strings` próprio | Git Bash não tem `strings` | |
| Windows SDK 10.1.26100 | `d3d9on12.h` | |

### Runtime / entrega de imagem
- **Virtual Desktop Streamer** (VDXR): registra sozinho o `ActiveRuntime` (64 e WOW6432Node) com Streamer rodando + Quest conectado. Expõe D3D11/D3D12, `XR_KHR_composition_layer_cylinder`, `XR_FB_display_refresh_rate`.
- **120 Hz** só ligando no app Virtual Desktop/Quest (o `xrRequestDisplayRefreshRateFB` não faz efeito sozinho). Jogo a 60 + headset a 120 = razão 1:2 limpa.
- Alternativas documentadas, não usadas: SteamVR (runtime 32-bit), Meta Link, host 64-bit.

### Dependências do jogo-alvo (checar no Sherlock)
- Exe 32-bit? SHA-1 exato (endereços valem só para ele).
- API gráfica (D3D9? D3D8? D3D10/11? OpenGL?) e se o jogo usa `d3dx` (matrizes `D3DXMatrix*`).
- Entrada: DirectInput (hookável) vs. WM_*/RawInput.
- Patches da comunidade já instalados (HD patch, widescreen fix) e **ASI loader** já existente (aqui o `Engine\dinput8.dll`). **Conflito de nome de DLL** com o loader.
- Limite de FPS e o que quebra acima dele.
- Mundo: eixo (Z-up?), mão (RH/LH), escala (1 u = 1 cm aqui, ~olhos a 180).

### Dependências do standalone
- Quest 2: Android 14 arm64, sideload (SideQuest/MQDH ou `adb`). **A instalação do APK ainda exige PC ou celular.**
- Winlator (LGPL-2.1) + Vortek (Vulkan do Wine serializado para renderizador nativo) + DXVK **1.10.3** (o 2.x exige Vulkan 1.3, o Vortek não oferece).
- Android SDK (platform 35, build-tools 35, NDK 24.0.8215888, CMake 3.22.1) + JDK 17 portátil (winget travou em UAC).
- Loader OpenXR Khronos (1.1.63 por prefab), manifesto com `com.oculus.intent.category.VR` + `IMMERSIVE_HMD`, permissões/`queries` do OpenXR.
- Rootfs do Winlator com caminho fixo `com.winlator` (o fork mantém o pacote; assinatura diferente obriga a **desinstalar o oficial** → fazer backup completo antes).

---

## 4. Pontos críticos (onde o projeto pode morrer)

1. **Entregar o frame D3D9 ao OpenXR no processo 32-bit.** Rotas testadas:
   - `Direct3DCreate9Ex` → **crash** na init (`Lock` de vertex buffer DEFAULT não dinâmico devolve ponteiro nulo; o jogo escreve sem checar). O device do jogo precisa continuar D3D9 comum.
   - Textura compartilhada no device D3D9 comum → `D3DERR_INVALIDCALL`.
   - **D3D9On12 funcionou** (nós criamos device+fila D3D12 e passamos via `D3D9ON12_ARGS`).
2. **Ordem dos hooks com o patch da comunidade.** Hookar o `Present` *real* (via device dummy 9On12, vtable[17]) põe o mod **depois** do gamma do patch. Hookar o vtable do device do jogo dava imagem **acinzentada** (cópia antes do gamma).
3. **Reentrada da função de render por olho.** Exige achar: SetTransform do wrapper (ponto ideal para trocar VIEW/PROJ), `Present` (neutralizar na 1ª passada), passada de texturas dinâmicas (rodar 1×), culling por frustum (planos por câmera: restaurar depois).
4. **Custo ×2 da cena** em CPU single-thread. No PC ok (~570 draws × 2 a 60 fps); no Quest emulado é o gargalo (ver §7).
5. **Efeitos em espaço de tela**: HUD, legendas, pós-processo. Não foram resolvidos de forma limpa por manipulação de projeção (ver §6).
6. **Cutscenes que tomam a câmera** e menus que continuam atualizando a câmera do jogador: detectar o modo é difícil.
7. **Teto de FPS** (60 aqui): acima disso física/scripts quebram.
8. **Todo teste de conforto/estéreo exige uma pessoa no headset.** Isso dita o ritmo: log para o que dá, headset só para julgamento.
9. **Standalone**: viabilidade medida cedo (Q1) decidiu tudo. Critério de parada pré-definido: < ~60 fps em 2D ⇒ parar (estéreo renderiza duas vezes).

---

## 5. Lições técnicas — PC

### Sondas de D3D9
- O traço do `F11` escreve `Present` **antes** das chamadas D3D do próprio mod (entrega ao headset): elas aparecem como começo do quadro seguinte. No Sherlock, o `StretchRect` dessa entrega foi tomado como cópia do jogo e custou uma sonda e uma sessão do usuário. Conferir se a chamada some sem headset antes de atribuí-la ao jogo.
- Exercitar a detecção de uma sonda (no menu, se der) antes de pedir uma sessão.

### Câmera e cabeça
- O "0 updates/s" no log inicial era o **menu**, não ausência de chamada: sempre logar com o jogador em gameplay antes de concluir que um hook é inútil.
- Identificar a câmera do jogador por: `node != 0`, FOV recalculado todo quadro, chamada 60×/s.
- Pós-processar a view **depois** do `UpdateView` original (compor rotação da cabeça em fwd/up + recalcular frustum).
- Braços/arma derivam do nó de cena, não da câmera: girar só a câmera deixa os braços para trás.
- **Direção de andar** lê o yaw do corpo, não a câmera: hook no controlador de rotação do jogador e compor o yaw da cabeça no quaternion (`q' = q ⊗ qz(-D)`). Cuidar para não somar em dobro (base de yaw antes do patch) e para o controlador devolver o quaternion original quando a pilha está vazia.
- Recentrar (F8 / segurar Menu) fixa referência de yaw e posição. Entrar em painel (pausa/cutscene) só move o painel; **não** muda a referência do jogo (senão o mundo gira ao fechar).

### Estéreo
- Projeção **simétrica** cobrindo os dois olhos (maior tangente por eixo) para HUD/legendas não divergirem; OpenXR aceita qualquer FOV na camada.
- Posição do olho = nó + (olho − referência) × `WorldScale`. Escala 1 u ≈ 1 cm confirmada testando `WorldScale=250` (exagerado, mundo "miniatura") vs 100.
- Sempre capturar cada olho **antes** do gamma do patch e reaplicar a rampa num passe próprio (capturar a rampa por hook na função que a escreve).
- **Estado do device por olho vaza**: o céu sumia só num olho porque o cache de render states da engine (não o do D3D) trazia `CULLMODE` diferente; cúpula vista por dentro era descartada por CCW. Correção localizada: forçar `CULL_NONE` no desenho do céu na 2ª passada. Lição: quando algo aparece só num olho, **comparar render states do 1º desenho entre as passadas** (sonda `skyprobe`).
- Mapa de sombra gravado "uma vez por quadro" na passada errada deixou o 1º olho um quadro atrasado; e um `Clear` de depth do jogo **depois** do Present do olho 1 invalidava o mapa antes do olho 0. Lição: o `Present` do jogo acontece **dentro** da passada; mapear exatamente quando cada limpeza/captura ocorre.
- Occlusion queries e efeitos dependentes de câmera (reflexo da água chama `SetProjection` numa câmera espelhada **dentro** do render): impor a projeção do olho nessas chamadas e preservar flags que alternam por chamada (flag da água).

### Entrada
- Injetar nas leituras DirectInput (um hook cobre teclado e mouse se usam o mesmo `GetDeviceState`). Mapear para **ações da tabela de teclas do jogo**, não para teclas fixas, para respeitar remapeamento do usuário.
- Mouse DirectInput `EXCLUSIVE|FOREGROUND`: a janela do jogo precisa ter foco; sem foco (painel do VD) = tudo solto.
- Giro = deslocamento de mouse injetado (yaw continua oficial). **Autocalibrar** contagens/grau pelo yaw do corpo (≈22,7/° aqui). Em aberturas o jogo ignora giro: não calibrar nesses trechos.
- Toque curto não pode se perder entre a thread XR e a leitura do jogo: contador de toques.

### Detectar menu (a armadilha mais cara)
- O byte "cursor visível" do jogo fica preso em 1 ou **pisca 1–2 quadros** em gameplay (avisos 2D). Resultado: "toque duplo" em botões.
- Solução final: **travar o destino de cada botão do aperto até soltar**, e só trocar o modo do analógico direito depois de ~0,15 s estável. Botões com o mesmo destino em qualquer modo sempre que possível.
- Medir primeiro (log por botão com o alvo resolvido) antes de teorizar; as duas primeiras causas hipotéticas estavam erradas.

### Painel para menus/cutscenes
- Cutscenes que tomam a câmera → contador global (inc/dec); menus/inventário → cursor do jogo. Mostrar em **painel curvo** (`XR_KHR_composition_layer_cylinder`) com a projeção original do jogo (16:9). Isso também resolveu o inventário "esticado".
- Cursor desenhado dentro do `Present` do jogo, depois da captura: chamar a rotina de desenho do cursor antes de capturar quando em menu.

### Conforto
- Balanço ao andar medido em 1–2 cm rms e tremores/insanidade não incomodaram: **medir antes de filtrar**. Vinheta e filtro ficaram opcionais.
- Sentado + recentrar é suficiente; room-scale foi acrescentado depois (corpo segue a cabeça, câmera para na parede com limite).

### Braços / IK / armas
- Sonda só de log ("7a") em 3 execuções respondeu tudo antes de escrever IK. Vale repetir.
- IK próprio (2 ossos), gravando pelas funções de nó do jogo **depois** do update dos braços.
- **Canhoto (Hand=L) é requisito**: espelhar o conjunto braços+arma por reflexão na raiz + culling invertido no desenho. Relevo/binormal das malhas refletidas fica invertido (shaders de skinning); aceito.
- Premissas de IDs de osso se mostraram erradas duas vezes (mão de apoio "embutida" era outra arma): **confirmar no headset**.
- **Sherlock (5.4):** a IK escreveu direto na matriz final dos ossos (espaço do modelo), antes da 1ª passada do estéreo, e a animação volta no fim do quadro. Medir com o Frida a transformação do ator e o eixo de cada osso antes de codar deixou a IK certa no primeiro teste no headset.
- **Esconder ossos zerando a base mexe no culling.** No Sherlock, o volume de culling do corpo é transformado por uma matriz de osso. Com a pélvis colapsada, ele virou um ponto (raio 0), e os braços sumiam quando a pélvis saía da vista. Quando algo some conforme a direção do olhar, procurar o teste de frustum do objeto (sonda no método de teste, filtrando por distância ao jogador).
- Armas de duas mãos: encaixe por proximidade com histerese (12 cm prende, 20 cm solta), mira pela linha mão-da-arma → mão-de-apoio.
- Tiro "seguia o olhar" na espingarda: o tiro tinha caminho próprio, não só a origem; corrigir **ambos** (origem e direção).

### Interação pela mão
- O ponto de interação do jogo não estava na maçaneta (≈31 cm à frente da porta): medir com sonda e definir regra por distância à linha entre marcadores.
- Portas seguindo a mão funcionaram tecnicamente mas o usuário não gostou; **o que ficou foi "abrir andando" + grip em notas**. Implementar barato primeiro, deixar chave no ini.

### Lanterna / iluminação (se o jogo-alvo for escuro)
- Profundidade legível no D3D9On12 via INTZ: provar com sonda antes de qualquer luz.
- ps_3_0 só funciona com vs_3_0; para usar o **vs do próprio jogo**, repetir os desenhos com um ps nosso que grave só a cor da textura (buffer de cor), e iluminar no passe de gamma. Normais reconstruídas da profundidade.
- Fases: luz sem textura (cinza chapado) → buffer de cor → NPCs/móveis no buffer → sombras (mapa próprio + PCF). Cada degrau aprovado no headset.
- Modelo da lanterna do jogo não servia ao jogador (a sonda provou): modelo externo `.obj` desenhado **na passada da cena** (não depois), senão ficava atrás/dentro do braço.

### HUD e legendas (lição negativa)
- Encolher o ortho do GUI **não** move as legendas (texto não usa a PROJECTION da engine). Desviar o GUI para textura e compô-la reduzida: usuário rejeitou.
- O que funcionou, mais tarde: **ler o texto das legendas do jogo e redesenhá-lo numa camada própria** (parada no mundo ~1,2 m, ~20° abaixo), escondendo a original no gameplay.
- Para outro jogo: planejar HUD/legendas como camada separada desde o começo; HUD em ~100° de FOV vertical é ilegível.

### Corpo a corpo
- Chamar o teste de acerto do jogo direto, com várias linhas ao longo da arma e do caminho desde o quadro anterior. O teste não identifica o alvo → "um acerto por golpe".
- A chamada direta pula efeitos que o caminho normal faz (ruído para NPCs): refazer à mão.

### Processo / robustez
- Hooks opcionais: se o prólogo não confere ou falha → log e segue sem o recurso (mono), nunca crash.
- **Jogo não termina ao fechar** (processo preso, intermitente): suspeita de thread OpenXR `detach` sem `xrEndSession`/`xrDestroyInstance`. Tratar o encerramento desde cedo.
- Backups antes de cada instalação (`build/backup/*`), log de cada sessão arquivado.
- GUI de configuração (PySide6 → exe único) edita o ini preservando comentários; vale quando passam de ~30 chaves.
- **Sonda de leitura sem compilar:** anexar o Frida ao `game.exe` em execução (hooks de contagem e leitura de memória) responde perguntas de sonda em minutos, sem instalar nem compilar o `shvr.asi` e sem atrapalhar o build de outra tarefa que esteja instalado. Copiar o `shvr.log` antes, porque a sessão o sobrescreve. Na 5.4 (2026-12-16), duas sessões curtas acharam a regra que esconde o corpo e a testaram na tela (`07-corpo-ik.md`). Para mudar o jogo, carregar um script separado, com travas (modo, ator, tempo-limite) e só com o usuário olhando a tela.
- **Flags lidas por um timer pegam estados do meio do quadro.** Na 5.4, bits que o jogo liga e limpa dentro do quadro pareceram presos e levaram a uma hipótese errada ("a função não roda"). Contar chamadas com hook antes de concluir que algo não roda.

---

## 6. Lições técnicas — Standalone (Quest 2)

### Viabilidade (Q1)
- Teste mais barato possível: Winlator oficial por sideload, **jogo original sem mod**, medir fps numa cena pesada. 720p ≈ 60 fps; 640x480 até 80 fps → limite é **CPU emulada (Box64)**, não GPU.
- Estimativa para VR: ~36–45 fps ⇒ alvo **36 fps com reprojeção**; 72 fora de alcance.
- Vídeos **WMV** de abertura **travam** o jogo no Wine: renomear a pasta (`pcvideo_off`).

### Ponte OpenXR (Q2–Q3)
- Mod roda no Wine, mas **OpenXR/D3D12/9On12 não existem lá**: backend alternativo (`Backend=Bridge`) com a mesma interface (`vr.h`) e desvio mínimo no `vr.cpp`. As passadas por olho do mod são D3D9 puro e serviram sob DXVK sem mudança.
- Protocolo binário com **magic de versão** (`Q3PS`/`Q4PS`...) para app e mod desatualizados se recusarem em vez de dessincronizar. **APK e `.asi` sempre instalados juntos.**
- **Faixa de sincronia nos pixels**: o mod escreve número de quadro (+ marcador de orientação) numa faixa da imagem; o app busca no histórico a pose daquele quadro e a usa na camada. Sem isso a imagem "pula" ao girar a cabeça.
- **Bug do "pulo ao girar"** (só rotação, não translação): o Vortek tem **um único AHardwareBuffer por janela**; no `IMMEDIATE` nem copia, e o app lia pixels de um quadro com pose de outro. Correção: aceitar quadro só com a faixa **igual nos 4 cantos**, copiar para textura própria, conferir de novo, e reenviar a imagem anterior quando não há quadro novo.
- Sessão OpenXR **dentro da `XServerDisplayActivity`** (o `onPause` suspende o Wine; headset fora do rosto = jogo congela).
- Trava de fps pelo `d3d9.maxFrameRate` do DXVK (DXVK ignora `PresentationInterval`; sem trava rodava a ~515 fps e o jogo é instável acima de 60).
- Swapchain **sRGB** com linearização no shader (RGBA8 é tratado como linear pelo compositor).
- Inicialmente cada olho 1024x768 espremido para 512x768 no backbuffer: nitidez ruim era do **transporte**. Corrigido com janela própria 2W×H e swapchain extra do D3D9.

### Desempenho
- Medir primeiro: linha `Perf:` por segundo (ms por passada, captura, Present, resto) + `VrApi` do logcat (níveis/clock, GPU%, CPU%). O custo acompanhou o **número de desenhos** (~20 µs por desenho emulado).
- Clock máximo (`XR_EXT_performance_settings`): ~17% menos CPU por desenho (aceito: calor/bateria).
- DXVK 2.x e ajustes agressivos do Box64 descartados (compat/risco de travar).
- **Corte por distância** (`[Cull]`): hook na coleta de objetos do mundo (esfera × frustum), corta `distância − raio > DistCm`. Ganho em áreas abertas. **Regra do usuário: tudo que reduz qualidade tem chave no ini.**
- Não existiu menu de gráficos no jogo (P3 caiu); jogo com 4 planos de frustum, reduzir far não corta nada.
- Quedas a 16–28 fps causam "warp": compositor só reprojeta rotação.

### Ambiente Android/Winlator
- Reinstalar o APK **zera permissão de armazenamento**: `adb shell pm grant com.winlator android.permission.READ_EXTERNAL_STORAGE` (e `WRITE`). Sintoma: Wine não lê `D:` e o exe não abre.
- Só o **atalho** (Shortcuts) abre a activity imersiva; o botão play do contêiner abre 2D e o mod fica "sem conexão".
- `.desktop` do atalho: `Exec` precisa de 4 barras invertidas por separador (o Winlator desfaz o escape duas vezes).
- Headset fora do rosto: simular proximidade com `adb shell` (`prox_close`, `automation_disable`) permite testes sem usuário, mas o foco vai para o `vrshell`.
- O app não lê `/sdcard` via `run-as`: copiar por `/data/local/tmp` (chmod 644) + `run-as cp`.
- Git Bash troca `/dev/null` por `nul` em alguns comandos Windows → arquivo de 1 GB lixo dentro de backup. Cuidado com redirecionamentos.
- Backup completo (`tar` via `run-as`) antes de trocar o app oficial pelo fork; instalação sem PC (ícone que prepara rootfs, contêiner, mod e abre o jogo) fecha a experiência.
- `adb` pode cair no meio de uma medição longa: tornar o app autossuficiente (ciclo de clock por clique dos dois analógicos, em vez de `setprop`).

---

## 7. Armadilhas gerais (erros que custaram tempo)

| Armadilha | Como evitar |
|---|---|
| Concluir pelo log de menu que o hook não serve | Logar só em gameplay; confirmar com 2ª rodada |
| Teorizar sobre toque duplo | Log de cada botão com o alvo resolvido |
| Estado preso de flag de menu | Medir quem escreve e quem roda por quadro |
| Gamma/cinza | Hookar o `Present` real, depois do patch |
| Mapa de render lido da pilha errada ("objeto do mundo chama Present") | Confirmar na lista de objetos da cena (vtables) |
| Capturar na passada errada (1 quadro de atraso num olho) | Registrar a ordem exata de captura/Present/Clear |
| Premissas de IDs de osso/arma | Sonda + teste no headset |
| Instalar com o jogo aberto / processo preso | Renomear `.asi` → `.old`, copiar; tratar saída limpa |
| Mudar várias coisas e testar junto | Uma mudança por teste; backup antes; `A/B` por chave (F-keys / `setprop`) |
| Teclas F do mod colidindo com o jogo | Checar antes (F6/F8 já usadas, mudaram para F4/F5) |
| Texto do mod em português dentro do jogo | Rótulos desenhados pelo mod sempre em inglês |
| Recurso que reduz qualidade sem chave | Sempre liga/desliga no ini |

---

## 8. Checklist para o Sherlock Holmes: The Awakened (versão antiga)

**Fase 0 — descobrir o alvo (sem codar)**
- [ ] Exe: 32 ou 64 bits? SHA-1. Versão (GOG/Steam/retail). Há patch de comunidade (widescreen/HD)? Já há ASI loader/`dinput8.dll`/`d3d9.dll` proxy?
- [ ] API gráfica: `inspect_pe_imports` (summary). **[hipótese]** o título antigo usa uma engine própria da Frogwares sobre D3D9; confirmar. Se for D3D8/D3D11/OpenGL, a rota de entrega muda (D3D9On12 não serve).
- [ ] Entrada (DirectInput?), áudio, vídeo (codec: pode quebrar no Wine como o WMV aqui), scripts, formato de pacote de dados.
- [ ] Limite de FPS e comportamento acima dele.
- [ ] É um jogo 3ª pessoa? **[hipótese]** o Awakened usa câmeras 1ª/3ª pessoa alternáveis e muito diálogo/cutscene com câmera fixa → o painel curvo/tela de cinema será protagonista; estéreo real só em trechos de 1ª pessoa. Pode ser pedido um escopo de ambição mais baixo (nível B: tela virtual + cabeça).
- [ ] Mundo: eixo, mão (RH/LH), escala; câmeras (quantas, qual é a do jogador).

**Fase 1 — grill de escopo** (decidir antes de codar): nível de ambição (A VorpX / B tela virtual / C estéreo+6DoF / D controles), sentado, canhoto, conforto, idioma dos textos, regra de chave no ini, regra "sem fase sem autorização".

**Fase 2 — sonda XR 32-bit/64-bit** (cor por olho + pose) e escolha do runtime.

**Fase 3 — plugin só de log**: hooks câmera/Present; log por segundo; achar câmera do jogador.

**Fase 4 — rota de entrega**: se D3D9 + 32-bit → repetir D3D9On12 (cuidado com Ex). Se 64-bit → mais simples (SteamVR/D3D11 nativo).

**Fase 5 em diante**: cabeça → mapa de render → estéreo → controles → painel → conforto → extras. Standalone **só** depois de o PC estar sólido, começando pela Q1 (viabilidade 2D no Winlator) com critério de parada.

**Pontos que o Sherlock pode tornar mais fáceis/difíceis**
- Menos ação, mais inspeção/interação: a interação pela mão (grip em objetos) pesa mais que braços/IK/armas.
- Cutscenes e diálogos em câmera fixa: painel curvo em vez de estéreo.
- Vídeos: verificar codec no Wine (no CoC, WMV travou; foi preciso pular).
- Se o jogo for mais leve que o CoC (2007+, menos desenhos), o port standalone tem mais folga de fps.

---

## 9. Princípios de processo (valem para qualquer jogo)

1. **Sondas só de log antes de implementar.** Quase toda premissa de RE estava errada pelo menos uma vez.
2. **Registrar endereços e fatos no doc**, não só no Ghidra (anotações não persistem no Windows).
3. **Uma mudança por vez, com backup e log arquivado**; A/B por tecla ou propriedade para o usuário comparar no mesmo lugar.
4. **Marcar confiança** (observado / [web] / [hipótese]) em todo fato.
5. **Aprovação no headset define "pronto"**; "NÃO testado" fica explícito no diário até lá.
6. **Opções que reduzem qualidade ou arriscam estabilidade** ficam atrás de chave no ini.
7. **Distribuição é separada de desenvolvimento**: instalação sem PC, release com OK do usuário, conta gh correta.
8. Diário cronológico com resultados medidos, não intenções; decisões em rodadas numeradas.
