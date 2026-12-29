# Port PS5 do EmissaryRecomp: regras para agentes

Fork do EmissaryRecomp para rodar o Brawl nativo no PS5 (FW 14.42). Base: `1db3728` (v0.7.40). Branch principal do port: `ps5`.

Leia antes de mexer: `docs/ps5/ARQUITETURA.md` (decisões) e a sua tarefa em `docs/ps5/BACKLOG.md`. O resto de `docs/ps5/` é consulta.

## Regras

1. **Uma branch por tarefa, em worktree separada.** A partir de `ps5`: `git worktree add ../wt-<id>-<nome> -b ps5-<id>-<nome> ps5`. A pasta fica ao lado de `EmissaryRecomp/`, para que `../ref/` continue valendo. Não use `ps5/<nome>`: o git não permite, porque já existe a branch `ps5`.
2. **Um só agente usa o console por vez, e é o QA.** Os outros entregam o título pronto e a lista do que verificar.
3. **Nada do jogo entra no git.** Nem imagem, arquivo extraído, código traduzido, binário compilado, dump, save, spec de code variants ou log com dados do jogo.
4. **Código do PS5 fica em `ps5/`.** Mudança em `wiicompiled/` é mínima e fica atrás de `MKW_PLATFORM_PS5`, para continuar puxando o upstream. Não reformate nem renomeie código do upstream.
5. **O PC não pode piorar.** A linha de base dos testes está em `docs/ps5/toolchain.md`, seção 3.
6. **Todo ELF passa pela verificação de AVX-512** antes de ir ao console (`docs/ps5/toolchain.md`, armadilha 1).
7. **Licença antes de copiar.** Consulte `docs/ps5/precedentes.md`, seção 5. Mantenha cabeçalho e crédito. Nenhum arquivo da Sony.
8. **Nada sai desta máquina sem autorização.** Commit na branch da tarefa e merge local em `ps5` são livres. Push, PR, release e mensagem a terceiros só quando a pessoa responsável pedir.
9. **O arquiteto (sessão principal) revisa todo diff** antes do merge em `ps5`.

## Orquestração

**Se você foi chamado como subagente, ignore esta seção.** Faça só a tarefa recebida, na worktree recebida, faça commit na branch dela e relate. Não chame outros agentes e não edite o `BACKLOG.md`.

A sessão principal é o arquiteto e conduz o trabalho sozinha. A pessoa responsável não escolhe tarefa, papel nem ordem: "continue" basta. Esta seção é o pedido permanente para usar os subagentes de `.claude/agents/`.

Ciclo:

1. **Situar-se.** Leia `ARQUITETURA.md` e `BACKLOG.md`, e veja `git worktree list` e `git log ps5`. Retome o que ficou `[~]` antes de abrir tarefa nova.
2. **Escolher.** Pegue as tarefas desbloqueadas da fase mais baixa. Se a fase estiver bloqueada por algo que só a pessoa responsável fornece, siga com as tarefas das fases seguintes que não dependem disso.
3. **Delegar.** Marque `[~]`, crie a worktree e chame o papel da tabela. O pedido leva: ID, caminho absoluto da worktree, critério de "pronto quando", documentos e arquivos a ler, e o que fica de fora. Faça você mesmo o que for menor que o próprio pedido.
4. **Paralelizar com limite.** Tarefas independentes andam juntas, mas só uma compilação pesada por vez e um só QA no console.
5. **Revisar.** Leia o diff inteiro e repita a verificação principal. Devolva com o defeito apontado; depois de duas devoluções, assuma a correção.
6. **Provar.** O que só o console prova vai para o `qa` antes do merge.
7. **Fechar.** Merge em `ps5`, marque `[x]` com data e evidência em uma linha, remova a worktree que você criou e volte ao passo 2.

Não pare entre tarefas para pedir confirmação. Pare só quando:

- a saída da fase precisar de alguém na frente da TV ou do controle;
- tudo o que resta depender da pessoa responsável (dump, conta, equipamento);
- uma decisão da `ARQUITETURA.md` cair e a troca mudar o escopo ou o resultado para quem joga;
- a ação for uma das que exigem autorização nas regras acima ou em "Máquina e console".

Ao parar, diga em poucas linhas: o que ficou pronto, o que falhou, o que vem a seguir e o que precisa da pessoa.

## Armadilhas que já custaram tempo

- `__linux__` não existe no alvo PS5. Um `#if defined(__linux__)` some em silêncio.
- `game_switch/` é a troca vanilla/mod em execução, não o Nintendo Switch.
- `/app0` aceita escrita. `/data` não é visível para o título.
- Threads sem tamanho de pilha têm 64 KiB fora da `libps5platform`.
- `sysconf` responde 16 CPUs; são 13.

## Máquina e console

- No máximo 5 jobs de compilação; a RAM livre costuma ficar em 4 GB.
- Enviar, registrar e lançar títulos do port é livre, desde que nenhum jogo ou aplicativo esteja aberto no console. Se houver, pergunte antes.
- Não reinicie o console, não mude o autoload, não atualize o firmware e não apague o que não foi criado pelo port sem autorização.
- O console não entra na PSN.

## Como relatar

Diga o que foi verificado e como. Separe o que rodou no console do que só foi lido no código. Se um teste falhou, cole a linha decisiva. Se um passo foi pulado, diga.
