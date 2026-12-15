# 00 — Descoberta do alvo (Fase 0)

Fatos duráveis sobre o jogo. Confiança: **observado** (medido nesta máquina) / **[hipótese]** (não confirmado).
Instalação analisada: `C:\GOG Games\Sherlock Holmes - The Awakened` (GOG, gameId 1460731213).

## 0.1 Exe, bitness, SHA-1 e edição (#8)

### `game.exe` — observado

| Campo | Valor |
|---|---|
| Tamanho | 4 907 008 bytes |
| SHA-1 | `68CD30DF543A5003809605E7108E17E3594459DA` |
| Machine | `0x14C` = **x86 (32-bit)** |
| Optional header | `0x10B` (PE32) |
| ImageBase | `0x00400000` |
| Characteristics | `0x010E` (EXECUTABLE, 32BIT_MACHINE; **sem** LARGE_ADDRESS_AWARE) |
| DllCharacteristics | `0x0` (sem ASLR, sem DEP/NX opt-in) — endereços fixos, hooks por endereço viáveis |
| Timestamp do PE | 2012-04-19 09:44:34 UTC |
| Resource VersionInfo | ProductName "Game Tools Dialogs", Company "Frogwares" (herdado de diálogo; não identifica a edição) |

Consequências: o runtime XR e o `.asi` precisam ser **32-bit** (mesmo caso do CoC). Os endereços deste projeto valem **só** para este SHA-1.

### Edição — observado

- GOG "Sherlock Holmes: The Awakened **Remastered**" (`goggame-1460731213.info`). O atalho diz "Remastered", mas o exe é o **motor antigo da Frogwares** (build de 2012 do remaster de 2008), **não** o remake de 2023 (esse seria outro produto, 64-bit).
- `game.ini`: `id = "sh3_deluxe"`, `version = "1.0"`, `min_simulation_fps = 40` (ver #12).
- Evidências de engine antiga: `d3dx9_32.dll` (2009) e `D3DX9_42.dll` (2010) na pasta, `msvcr71.dll`, `shaders.0050` (2008), dados em `000\*.pak` (`game.pak`, `texture.pak` 1,6 GB, `sounds*.pak`, `texture3d.pak`, uma `.pak` por idioma: de/en/fr/it/pl/ru).
- Conclusão: **é o jogo antigo**; alvo confirmado.

### Arquivos relevantes na raiz

`game.exe`, `game.ini`, `user.ini`, `data.txt`, `shaders.0050`, `splash_screen.dds`, `d3dx9_32.dll`, `D3DX9_42.dll`, `msvcr71.dll`, `language_setup.exe`, DLLs/`.info`/`.hashdb` do GOG. Subpastas: `000` (paks), `logo`, `_loc`.
Nenhum `dinput8.dll`/`d3d9.dll`/`.asi` na raiz (detalhe em #10).

## 0.2 API gráfica (#9)

Método: parse da tabela de imports do `game.exe` (PE32, import + delay-import) e busca de strings no binário. Sem decompilar; sem executar o jogo.

### Imports estáticos — observado

| DLL | Funções |
|---|---|
| `d3dx9_42.dll` | 15: `D3DXMatrixInverse`, `D3DXMatrixTranspose`, `D3DXPlaneFromPointNormal`, `D3DXPlaneTransform`, `D3DXCreateRenderToSurface`, `D3DXCreateBuffer`, `D3DXGetShaderConstantTable`, `D3DXCreateTextureFromFileInMemoryEx`, `D3DXCreateCubeTextureFromFileInMemory`, `D3DXFillTexture`, `D3DXFillCubeTexture`, `D3DXCheck*Requirements`, `D3DXGetImageInfoFromFileInMemory`, `D3DXSaveTextureToFileInMemory` |
| `DINPUT8.dll` | `DirectInput8Create` |
| `DSOUND.dll` | só ordinal `#11` [hipótese: `DirectSoundCreate8`] |
| `PhysXLoader.dll` | `NxCreatePhysicsSDKWithID`, `NxGetCookingLib`, `NxGetUtilLib`, `NxReleasePhysicsSDK` (**NVIDIA PhysX 2.x**) |
| `KERNEL32` (69), `USER32` (42), `GDI32` (3), `ADVAPI32`, `SHELL32`, `VERSION`, `MSVCR71` (131) | — |

**Não há import estático de `d3d9.dll`.** Não há delay-imports.

### Strings no binário — observado

- Presentes: `d3d9.dll`, `Direct3DCreate9` (sem `Ex`), `LoadLibraryA`, `GetProcAddress`, `d3dx9_42.dll`.
- Ausentes: `d3d8`, `d3d10`, `d3d11`, `dxgi`, `opengl32`.

### Conclusão

- **Direct3D 9** (`IDirect3D9`, **não** `Ex`), carregado em tempo de execução por `LoadLibraryA("d3d9.dll")` + `GetProcAddress("Direct3DCreate9")` [hipótese de fluxo; confirmar por xref na Fase 3]. Matrizes pelo `D3DX9_42` (importado) — a pasta traz também `d3dx9_32.dll`, sem import estático (uso a verificar).
- Implicação: um proxy `d3d9.dll` na pasta do jogo seria carregado pelo `LoadLibraryA` (mesma pasta tem prioridade); alternativa é hook de `Direct3DCreate9` via ASI. Ver conflitos em #10.
- **Rota de entrega**: a mesma do CoC — D3D9 comum no jogo (não `Ex`, pois o `Direct3DCreate9Ex` crashou no CoC) + **D3D9On12** para entregar ao OpenXR em processo 32-bit. **[hipótese]**, a provar na Fase 4 (#20). Esta rota depende de Windows 10+ (`d3d9on12`), presente aqui.
- Custo/risco: **PhysX 2.x** (`PhysXLoader.dll`) e `min_simulation_fps = 40` indicam física atrelada ao tempo — relevante para #12.

## 0.3 Patches da comunidade e ASI loader / DLL proxy (#10)

Método: listagem da pasta de instalação (recursiva), `user.ini`/`game.ini`, KnownDLLs do Windows e DLLs de sistema 32-bit. Sem executar o jogo.

### Estado da instalação — observado

- **Nenhum** patch de comunidade, ASI loader ou DLL proxy instalado. DLLs na pasta: `d3dx9_32.dll`, `D3DX9_42.dll`, `msvcr71.dll`, `GameuxInstallHelper.dll`, `goggame-1460731213.dll` (GOG). Sem `.asi`, sem `dinput8.dll`, `d3d9.dll`, `dsound.dll` locais. Nenhuma subpasta de mods (só `000` = paks, `logo`, `_loc`).
- `user.ini`/`game.ini` são os originais de fábrica (script/logo/idioma); não há widescreen/HD fix. O jogo está limpo: **não há conflito de nome de DLL hoje**.
- `PhysXLoader.dll` não está na pasta do jogo: vem do sistema, em `C:\Program Files (x86)\NVIDIA Corporation\PhysX\Common` — observado em 2026-12-15 (corrige a indicação anterior de `SysWOW64`). Essa pasta **não está no PATH** desta máquina: abrir o `game.exe` direto dá "PhysXLoader.dll não foi encontrado", com ou sem o mod.

### Candidatos a DLL proxy — observado

| DLL | Importada por | KnownDLL? | Proxy local carregado? |
|---|---|---|---|
| `dinput8.dll` | import estático | não | **sim** (pasta do exe tem prioridade) → ponto de entrada natural do Ultimate ASI Loader, como no CoC |
| `d3d9.dll` | `LoadLibraryA` em tempo de execução (ver 0.2) | não | sim, se carregada por nome simples |
| `dsound.dll` | import estático (ordinal) | não | sim |
| `D3DX9_42.dll` | import estático | não | já existe um local (versão da Microsoft, 2010) |

KnownDLLs desta máquina (Windows 11) não incluem nenhuma delas.

### Risco de conflito — resumo

- **Baixo.** Sem patch/loader prévio, `dinput8.dll` local como ASI loader não colide com nada. O CoC tinha o loader embutido em `Engine\dinput8.dll`; aqui seria instalado por nós.
- Se o usuário instalar depois um widescreen/HD fix (o formato típico é `.asi` + loader em `dinput8.dll` ou `d3d9.dll`), pode haver **colisão de nome**: usar um único loader e carregar o nosso `.asi` por ele.
- Hookar o `Present` real (via device dummy, vtable) e não o device do jogo, para ficar depois de qualquer pós-processo de patch (lição do CoC). Hoje sem patch, o cuidado vale só se um for instalado.
- A pasta GOG usa **msvcr71.dll** local: o `.asi` não deve depender do CRT do jogo (linkar estático).
- Antes de instalar qualquer loader: backup da pasta (`build/backup/`), igual ao CoC.

## 0.4 Entrada, vídeo, áudio e pacotes de dados (#11)

Método: imports do `game.exe`, strings do binário e primeiros bytes dos `.pak`. Sem executar o jogo, sem decompilar.

### Entrada — observado / [hipótese]

- **DirectInput 8** (`DINPUT8.dll!DirectInput8Create`, import estático) — observado. Mesmo caso do CoC: hookar `DirectInput8Create`/`GetDeviceState` é viável, e um `dinput8.dll` local também carrega (0.3).
- Também usa `GetKeyboardState` e `ClipCursor` (USER32) — observado. **[hipótese]** teclado/mouse por DirectInput no gameplay e Win32 em menus/diálogos; qual caminho cada tela usa fica para a Fase 5+ (controles).
- Sem `XInput`, sem `RawInput`, sem `joyGetPos`: **gamepad provavelmente só via DirectInput** [hipótese].
- Mouse com `ClipCursor`: a janela do jogo precisa de foco, como no CoC.

### Vídeo — observado / [hipótese]

- A string `.bik` está no binário e **não há `binkw32.dll`** nem import de Bink → **[hipótese]** Bink linkado estático (vídeos `.bik`, provavelmente dentro de `game.pak`; não há `.bik` solto na pasta). Intro: `logo\logo_frogwares.jpg` e `logo_ageia.jpg` são imagens, não vídeo.
- Risco Wine/Winlator (standalone): Bink é decodificado em software dentro do exe, então **a priori não depende de codec do sistema** (ao contrário do WMV do CoC). Confirmar só na Q1. **[hipótese]**
- Sem `quartz`/`wmvcore`/`msvfw32` nos imports ou strings → nenhum codec do Windows envolvido — observado.

### Áudio — observado / [hipótese]

- `DSOUND.dll` importada só por ordinal `#11` [hipótese: `DirectSoundCreate8`]: **DirectSound** direto, sem XAudio/OpenAL — observado que não há outras libs de áudio.
- Dados de som são **Ogg Vorbis** (`OggS`/`vorbis` no exe; `sounds*.pak` começam com `OggS`) decodificados no próprio exe (sem `ogg.dll`/`vorbis.dll`) — observado. Strings `fmod` existem (provável nome de chave de config, não biblioteca) [hipótese].
- No Wine: DirectSound funciona via `dsound` do Wine; sem risco conhecido.

### Física

- **NVIDIA PhysX 2.8.4.9** pelo `PhysXLoader.dll` do sistema (ver 0.3) — observado. Precisa estar instalado; no Winlator seria preciso levar essa DLL no prefixo [hipótese de risco].

### Pacotes de dados (`000\*.pak`) — observado

| Arquivo | Tamanho | Cabeçalho | Leitura |
|---|---|---|---|
| `game.pak` | 141 MB | `01 63 63 01 00 A0 C1 05 00 78 DA…` | blocos zlib (`78 DA`), com prefixo de tamanho; formato próprio [hipótese] |
| `en.pak` (e `de/fr/it/pl/ru`) | 9–15 MB | `01 …  78 DA…` | idem: texto/localização comprimido |
| `texture.pak` | 1,6 GB | `DDS ` (`44 44 53 20`) | **DDS concatenados** (sem compressão extra); `texture3d.pak` provavelmente idem |
| `sounds*.pak` | 150–195 MB | `OggS` | **Oggs concatenados** |

O texto de interface (para legendas/HUD no mod) vem dos `<lang>.pak`; formato interno ainda não descompactado. Não é necessário abrir os paks para o mod (hooks em runtime); só para ler textos/mapas de render, se for preciso.

### Conclusão

Entrada hookável por DirectInput8; vídeo Bink interno (sem dependência de codec do Windows); áudio DirectSound+Ogg; paks próprios. Nenhum bloqueio para o mod PC. Pendências confirmadas só no jogo rodando: onde o `.bik` fica, que telas leem teclado por Win32.

## 0.6 Perfil do jogo (#13)

Fonte: **relato do usuário** (conhecimento do jogo, não medido nem visto por mim). Confiança: **[relato]** = dito pelo usuário, ainda não verificado em sessão; **[hipótese]** = inferência minha. Itens em aberto no fim.

### Câmera — [relato]

- O jogo permite jogar em **1ª e 3ª pessoa** (alternável).

### Cutscenes — [relato]

- **Renderizadas em jogo** (motor), não pré-gravadas. Implicação [hipótese]: a câmera do jogo é tomada por script durante a cena, então dá para detectar o modo por estado de câmera (lição do CoC: cutscenes que tomam a câmera → contador/estado) e ainda aproveitar estéreo real nelas; só vídeos Bink (0.4) seriam tela plana.

### Telas próprias — [relato]

- Há momentos de **inspeção de objeto/pista em tela própria** (câmera/UI dedicada) → candidatos a **painel curvo** (mesma lógica do CoC para menus).
- **Inventário é 2D sobreposto** à tela → **precisa de alternativa em VR**. Ideia do usuário: algo parecido com a **roda de armas** feita no CoC (menu radial em torno da mão/controle, seleção por gesto/analógico). Decisão fica para a Fase 1 (#14); registrada aqui como entrada do grill.

### Efeitos no escopo (entrada para a #14) — [hipótese]

- Com 1ª pessoa jogável **e** cutscenes no motor, o **estéreo real (nível C) é possível** em gameplay e cutscenes; a 3ª pessoa precisa decidir se a cabeça controla a câmera de 3ª (provável: só 1ª pessoa em VR, 3ª como opção de tela de cinema).
- HUD/inventário/inspeção 2D → camada de painel separada desde o começo (lição "HUD e legendas" do CoC).

### Respostas adicionais do usuário — [relato]

- **Diálogos:** a câmera **não é fixa**; muda conforme **quem fala** (cortes entre planos por falante). Implicação [hipótese]: a câmera é tomada pelo script durante o diálogo, igual às cutscenes; estéreo real é possível, mas cortes bruscos pedem conforto (sem rotação forçada da cabeça) — decidir na Fase 1.
- **3ª pessoa:** **não importa**. **Decisão do usuário: o mod só joga em 1ª pessoa.** A 3ª pessoa fica fora do escopo (entra no grill #14 só para confirmar).
- **Mapa e minigames:** a **maioria é 2D** → painel curvo (mesma camada do inventário/inspeção).
- **Número de câmeras:** o usuário não sabe. Só se descobre por log/RE → **Fase 3 (#19)**; não bloqueia a Fase 0.

### Em aberto (precisa de jogo rodando)

- [ ] Screenshots dos tipos de tela (gameplay 1ª pessoa, diálogo, inspeção, inventário, menu, mapa/minigame) — opcional, ajuda o grill.
- [ ] Quais minigames **não** são 2D (confirmar jogando).

## 0.5 Limite de FPS (#12)

Método: PresentMon 2.6.1 (assinado pela Intel) no `game.exe`, sem hook; uma sessão de jogo (PID único), monitor 1920x1080 a 75 Hz, vsync desligado no jogo; segundo o usuário, limitadores do driver AMD também desativados.

### Medido — observado

- API em execução: D3D9 (`PresentRuntime`), modo `Composed: Flip`.
- Trechos estáveis: **75 fps** (mediana 13,33 ms), igual ao refresh do monitor.
- Mediana por frame: ~11 ms dentro do `Present`, CPU ocupada ~2 ms, GPU ~0,4 ms. Há muita folga; o limite é espera no `Present`, não desempenho.
- Um trecho de 30 s da captura teve média de **116 fps**: o jogo apresenta acima de 75 em alguma tela. **Não se sabe qual** (menu, carregamento ou gameplay), então isso não valida física acima de 75.
- O monitor oferece só 59/60/75 Hz em 1080p.

### Comportamento — [relato]

- Jogando nessa configuração, **tudo normal** (no CoC o teto era 60).

### Conclusão e pendência

- **75 fps é seguro** neste jogo. **Acima de 75 em gameplay: não testado.**
- Quem segura o `Present` em 75 com vsync desligado não foi identificado [hipótese: apresentação em tela cheia/composição ou o próprio jogo].
- Retestar na Fase 4, com o mod controlando o `Present`, ou pelo Virtual Desktop a 90 Hz. `game.ini`: `min_simulation_fps = 40` (piso de simulação).

### Achado: log do próprio jogo — observado

`%APPDATA%\Games\sherlock holmes - the awakened - remastered\log\game.log` registra resolução/refresh e tem as flags `[debug] input_log`, `script_call_log`, `quest_log` ativas. Pode ajudar na Fase 3 (identificar telas e cutscenes) antes de hookar. Não analisado em detalhe; é reescrito durante o uso, então copiar antes de analisar.
