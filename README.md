# Sherlock Holmes: The Awakened VR (shvr)

Mod VR para **Sherlock Holmes: The Awakened** (edição GOG "Remastered", motor antigo da Frogwares) no **Meta Quest 2**, via PCVR (Virtual Desktop).
Estéreo com a cabeça controlando a câmera, controles Touch, braços com IK, interação pela mão, legendas paradas no mundo e painel curvo para menus.

Projeto pessoal em desenvolvimento, sem vínculo com os detentores do jogo. O repositório não inclui o jogo.

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/R0A12CH5NW)

## O que você precisa

### Hardware
- Meta Quest 2 com os controles Touch
- PC com Windows 10 ou 11 e placa de vídeo com DirectX 12
- Rede boa entre PC e Quest (PC no cabo, Quest em Wi-Fi 5 GHz ou 6 GHz)

### O que instalar

| # | O quê | Onde | Para quê |
|---|---|---|---|
| 1 | Jogo, edição **GOG** "Sherlock Holmes: The Awakened Remastered" | [GOG](https://www.gog.com) | Outras edições não funcionam (o mod confere o `game.exe`) |
| 2 | **NVIDIA PhysX System Software** | NVIDIA | O jogo precisa dele, com ou sem o mod |
| 3 | **Virtual Desktop** no Quest | Loja Meta (pago) | Liga o Quest ao PC |
| 4 | **Virtual Desktop Streamer** no PC | [vrdesktop.net](https://www.vrdesktop.net) | Fornece o runtime OpenXR 32-bit (VDXR) |

SteamVR e Meta Quest Link não são necessários. O remake de 2023 é outro jogo (64-bit) e não é suportado.

## Instalação

1. Instale o jogo e abra-o uma vez sem o mod.
2. Baixe o `shvr-vX.Y.Z.zip` da [última release](https://github.com/Matheus-96/sherlock-holmes-the-awakened-vr/releases/latest) e extraia na pasta do jogo (a que contém `game.exe`). Entram `dinput8.dll` ([Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)), `shvr.asi` e `shvr.ini`. Ao atualizar, isso sobrescreve o `shvr.ini`.
3. Abra o Virtual Desktop no Quest, conecte ao PC e abra o jogo pelo PC.

Para desinstalar, apague `dinput8.dll`, `shvr.asi` e `shvr.ini` da pasta do jogo.

## Controles (padrão, destro)

| Controle | Ação |
|---|---|
| Analógico esquerdo | Andar (clique: andar/correr) |
| Analógico direito | Girar (suave; `[Controls] Turn=snap` para giro em passos) |
| Grip direito | Interagir com o objeto mais perto da mão (o ícone da mão aparece sobre ele) |
| Gatilho direito | Clique nos menus |
| Raio do controle direito | Aponta o cursor nos menus (no painel) |
| A | Inventário |
| B | Botão secundário |
| X | Dica |
| Y | Documentos |
| Menu (toque) | Menu principal |
| Menu (segurar 1 s) | Recentrar a vista e o painel |

Canhoto: `[Controls] Hand=L`. Os botões são remapeáveis em `[Buttons]` pelos nomes das ações do jogo.

## Legendas

As legendas do gameplay aparecem numa caixa própria, abaixo da linha do olhar, paradas no mundo: acompanham quando você anda e, no giro, só depois de 30°. Seguem a opção de legendas do jogo. Posição e tamanho em `[Subtitles]`.

## Teclado

| Tecla | Ação |
|---|---|
| F10 | Recentrar |
| F7 | Painel curvo / plano |

## Ajustes

Tudo fica no `shvr.ini`, comentado. Várias chaves valem com o jogo aberto: basta salvar o arquivo.

## Problemas

- **"PhysXLoader.dll não foi encontrado":** instale o NVIDIA PhysX System Software. Acontece com ou sem o mod.
- **Nada aparece no headset:** o Virtual Desktop Streamer precisa estar aberto e o Quest conectado antes de abrir o jogo.
- **O mod não faz nada:** veja o `shvr.log` na pasta do jogo. Com outra edição do `game.exe`, o log diz que o SHA-1 é diferente e os hooks não são instalados.

## Compilar (opcional)

Precisa do Visual Studio Build Tools com C++ (x86). Na raiz do repositório:

```bat
scripts\build.bat
powershell -ExecutionPolicy Bypass -File scripts\install.ps1
```

O `install.ps1` baixa o Ultimate ASI Loader (confere o SHA-256) e copia o `shvr.asi` para a pasta do jogo (`-GameDir` para outra pasta). `scripts\package.ps1 X.Y.Z` monta o zip da release.

## Desenvolvimento

- Roadmap nas [issues](https://github.com/Matheus-96/sherlock-holmes-the-awakened-vr/issues), uma milestone por fase.
- Fatos técnicos (endereços, decisões, medições) em [`docs/`](docs/).
- Regras do projeto em [`AGENTS.md`](AGENTS.md).

## Licenças

Componentes de terceiros (MinHook, OpenXR SDK, Ultimate ASI Loader) em [`scripts/licencas`](scripts/licencas).
