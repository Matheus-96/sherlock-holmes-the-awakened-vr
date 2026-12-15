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
