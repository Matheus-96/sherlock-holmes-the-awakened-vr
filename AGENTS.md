# AGENTS.md

## Repositório

- Remote `origin`: https://github.com/Matheus-96/sherlock-holmes-the-awakened-vr.git
- Sempre usar a conta GitHub **matheus-96** para este repositório (push, PRs, `gh`).

## Gestão do projeto

- O roadmap vive nas **GitHub Issues** (https://github.com/Matheus-96/sherlock-holmes-the-awakened-vr/issues). Não existe roadmap duplicado em `docs/`.
- Estrutura: **milestone por fase** (Fase 0 … Fase 4, Fase 5+, Standalone), uma **issue épica** por fase com sub-issues por tarefa. Dependências explícitas no corpo ("bloqueada por #N").
- Labels: `fase:0`…`fase:5`, `fase:standalone`; `tipo:sonda`, `tipo:impl`, `tipo:decisao`, `tipo:pesquisa`; `status:aguarda-headset`, `status:aprovado`, `status:bloqueado`; mais `bug` e `documentation`.
- Gate: nenhuma fase começa sem autorização do usuário. Implementação que depende de headset recebe `status:aguarda-headset`; só o usuário aprova (`status:aprovado`, comentado na issue). O agente pode fechar issues já encerradas (trabalho aprovado e mergeado).
- Branch por issue + PR. Commits e PRs usam `Refs #N`, nunca `Closes`. Merge só depois da aprovação.
- Fatos duráveis (endereços, offsets, decisões, resultados medidos) vão para `.md` em `docs/`; a issue guarda status e link. Marcar confiança: observado / [hipótese].
- Issues, PRs e docs em português; termos técnicos (hook, Present, swapchain) em inglês. Rótulos desenhados pelo mod dentro do jogo sempre em inglês.
- Templates em `.github/ISSUE_TEMPLATE/`: `tarefa` e `sonda`.
- Método e armadilhas: `docs/learned-lessons.md`. Os endereços do CoC não valem para este jogo.

## Rodar o jogo

- Antes de abrir o `game.exe` por shell, pôr o PhysX no PATH do processo. Sem isso aparece o erro "PhysXLoader.dll não foi encontrado", com ou sem o mod (`docs/00-descoberta.md`, 0.3):

```powershell
$env:PATH = 'C:\Program Files (x86)\NVIDIA Corporation\PhysX\Common;' + $env:PATH
$g = 'C:\GOG Games\Sherlock Holmes - The Awakened'
Start-Process "$g\game.exe" -WorkingDirectory $g
```

- Antes de ler o `shvr.log`, conferir a data dele: se o jogo não chegou a carregar o plugin, o arquivo é da sessão anterior.
