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
9. **O orquestrador lê todo diff** antes do merge em `ps5`. O `BACKLOG.md` é editado só por ele.

## Papéis

O chat é o `orquestrador`: escolhe a tarefa, planeja, delega e confere. **Não programa, não compila e não testa.** Os papéis estão em `.claude/agents/`:

| Papel | Modelo | Faz |
|---|---|---|
| `explorador` | Haiku | Localiza código. Só leitura |
| `dev-plataforma`, `dev-graficos`, `dev-rede` | Sonnet | Escrevem e compilam código, um por worktree |
| `qa` | Sonnet | Testa no PC e no console. Não corrige |
| `consultor` | Opus | Responde dúvidas difíceis. Não edita |

Neste projeto isso vale também para tarefas pequenas e substitui a regra global de resolver direto sem subagente. Este é o pedido permanente da pessoa responsável para usar os subagentes.

A separação é imposta por `.claude/hooks/limite-de-escrita.py`: o orquestrador só edita `docs/ps5/` e só roda git; o `qa` só edita `ps5/tests/`.

O histórico da conversa não chega aos agentes. O que não está nos docs, para eles, não existe: descoberta nova vai para o documento certo antes de a tarefa terminar. O plano de cada tarefa maior fica em `docs/ps5/planos/`.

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
