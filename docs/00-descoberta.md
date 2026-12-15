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
