# Backlog do port PS5

Uma tarefa por branch. Papéis em `.claude/agents/`; regras em `AGENTS.md`.

Só o orquestrador edita este arquivo. O ciclo de trabalho está em `.claude/agents/orquestrador.md`.

Marcas: `[ ]` a fazer, `[~]` em andamento, `[x]` feito, `[!]` bloqueado. "Dep." é a tarefa que precisa terminar antes.

## Retomar daqui

Escrito em 2026-12-30, depois da rodada da 6.7k. Trocar este bloco a cada marco: a pessoa responsável pediu para registrar e abrir uma sessão nova depois de cada um.

**Pronto:** Brawl jogável no PS5 (Fase 4). A tela inicial escolhe entre Brawl puro, Project+, P+Ex e Brawl Minus, todos a 59,9 fps com 2 lutadores, só com o interpretador, e liga ou desliga mods de arquivo (5.4 e 5.5). O rollback funciona no console e concorda com o PC, mas é lento. O controle de GameCube funciona pelo adaptador (4.12): a pessoa jogou duas lutas inteiras com ele. O JIT, a TLS nativa e o teto de compilação estão no título instalado.

**Título da 6.7h aprovado em 2026-12-29:** a pessoa responsável jogou uma luta com ele e não notou defeito de controle, som ou imagem.

**Em aberto, um agente por tarefa. Primeiro a rede:** 6.1, em andamento em `wt-6.1-rede` (`planos/6.1-rede.md`): um título mede cada peça de rede no console antes de o runtime mudar. **O título está pronto e o próximo passo é o `qa` rodá-lo no console (passo b), depois de a pessoa responsável liberar o console no `ufw` do PC.** O firewall também atrapalharia a 6.2. Depois:

1. **6.7, rollback até a janela do PC, 7 quadros, se possível** (pedido da pessoa responsável; `planos/6.7-velocidade.md`, "Caminho até a janela do PC"). Tudo no PC primeiro, um de cada vez, porque compilar estraga a medida:
   - **Parada desde 2026-12-30, e a rede passou à frente (6.1 a 6.3):** só ela dirá a que distância as voltas acontecem. O d7 e os 7 quadros voltam com esses números.
   - **6.7k, terminada:** as atualizações lentas são quadros de golpe, em que o JIT ainda gasta o teto de compilação inteiro. Com 1000 µs em vez de 2000, o p99 caiu de 18,59 para 17,94 ms e o maior atraso acumulado, de 13,3 para 6,4, mas o limite era 17,9: o padrão ficou em 2000. Testar 1000 e 500 na rede, por `BRAWL_JIT_BUDGET_US` (`planos/6.7k-teto.md`).
   - **6.7i, som segurado nos refeitos:** pronta e em `ps5`, aprovada no console.
   - **O d6 foi abandonado:** com o JIT ligado, as code variants do P+ rendem 0,2% no PC, contra um limite de 7% (`planos/6.7j-variants.md`).
   - **Decidir com a pessoa** se o desenho mais leve dos refeitos vira o padrão: `BRAWL_RESIM_LIGHT_LAST=1` deixa o quadro mal previsto mais um quadro na tela. Só aparece com rollback.
   - **Onde está hoje:** voltar 3 quadros leva 14,2 ms na mediana e 18,6 no p99, contra 16,7 disponíveis, com `BRAWL_RESIM_HIDE=1` e `BRAWL_RESIM_LIGHT_LAST=1`, que não são o padrão. O pico do JIT (d4) está resolvido por um teto de compilação por quadro e já está em `ps5`.
   - Antes de cada rodada: a trava ligada e cópia nova só do save e da configuração. **Os mods não se copiam nem se conferem** (pedido da pessoa responsável, 2026-12-30; `toolchain.md`, seção 6).
2. **Queda do console por lançamentos seguidos:** segunda vez, às 17:36 de 2026-12-29. No máximo 3 lançamentos por sessão; a regra inteira está em `toolchain.md`, seção 6.
3. **Congelamento abaixo:** esperar que se repita, com a vigia ligada (`ps5/tests/vigia.py <console> <pasta>`, só leitura). Não há o que corrigir sem uma segunda ocorrência.

A pasta de build do PS5 é `wt-4.8-traducao/build/ps5-game`, uma tarefa de cada vez. Ela está com o título da 6.7i (`10582d9`), sem a spec do P+, também em `wt-6.7i-som/build/titulo-6.7i/`; o da 6.7h está em `wt-6.7h-pico/build/titulo-6.7h/`, e o da 4.12, em `wt-6.7-velocidade/build/titulo-4.12/`. O disco do PC tem 35 GB livres.

**No console:** o título da 6.7h (`eboot.bin` sha256 `5fed040c…`), instalado em 2026-12-29, com o `userdata` da pessoa: Project+ escolhido, metal-mario desligado, a cheat `Tournament settings (Dolphin)` ligada só no Brawl puro. Cópias do save e dos títulos anteriores em `ref/mods/backup-console-2026-12-29/`, `-29b/`, `-29c/`, `-29d/` e `-29e/` (a última, inteira, com 14 GB, é de antes da rodada da 6.7f). A `-29g/`, de antes da rodada da 6.7i, tem só o que mudou desde a `-29e`: o `sd_card.raw` e 6 arquivos. **O estado atual da pessoa é a `-29e` com a `-29g` por cima**, conferido por hash antes e depois da rodada da 6.7k, em 2026-12-30. O `sd_card.raw` da `-29f` está corrompido e não serve (`toolchain.md`, seção 6). O `eboot.bin` da 4.12 (`5a6ee109…`) e o `env.txt` estão também em `-29f/`. O título da 6.7i só muda o rollback e não foi instalado para ela. Sobrou no console, nosso: `userdata.teste-6.7k` (a antiga `-6.7i`), `userdata.teste-6.7f` (só um `Config.toml`) e três `shot_scMelee+*.bmp` na raiz do título. A pessoa pode jogar entre as sessões: antes de testar, copiar de novo o save e a configuração, e devolver o estado que estiver lá.

**Permissões no console:** em 2026-12-29 a pessoa reabriu o ps5upload com `PS5UPLOAD_MCP_ASK=0`, que desliga os pedidos de confirmação dele, e pediu garantia de que nenhum agente apague nada indevido. **Ninguém mais confirma por nós: vale a regra "O que um agente pode mudar no console", em `toolchain.md`, seção 6**, e ela vai em todo pedido ao `qa`. Se o ps5upload for aberto sem a opção, os pedidos voltam, e um pedido sem resposta conta como falha.

**Worktrees já fundidas em `ps5`:** `wt-5.4-gestor-de-mods` e `wt-1.5-pplus` ficaram só pelo que está em `build/`, fora do git: os roteiros do build de teste da tela inicial e o jogo de PC com a spec do P+. O Project+ está em `/data/homebrew/PPSA99412/userdata.pplus`, com `NAND.*` e seis `rb-*.csv` de teste nossos. `PPSA99413` é a suíte de testes do JIT (6.7, passo d1). `wt-4.12-adaptador-gc` também já está em `ps5` e fica pelos registros do congelamento, em `build/qa-4.12c/`. `wt-6.7d-jit`, `wt-6.7e-tls`, `wt-6.7f-tls-jogo`, `wt-6.7g-refeitos`, `wt-6.7h-pico`, `wt-6.7i-som` e `wt-6.7k-teto` ficam pelas medidas e pelos títulos, em `build/`. A branch `ps5-6.7h-medidas` guarda, fora de `ps5`, o medidor de compilação por avanço (`BRAWL_JIT_ADVANCE`), que só funciona no PC.

**Defeito aberto:** com 4 lutadores no Project+, 17 quadros acima de 20 ms numa luta de 75 s, pior 116,7 ms; 5 são montagem de pipelines, 12 sem causa conhecida.

**Congelamento, 2026-12-29, causa desconhecida, visto uma vez:** Project+, Yoshi's Story, Pikachu (jogador 1, controle de GameCube) contra Zelda (CPU), com o título da 4.12. A imagem parou na entrada da Zelda, às 16:34:22, com o processo vivo e sem queda. O sistema já mostrava disco preso antes: um `fsync` do `kstuff.elf` começou às 16:29:55 e só voltou ao fechar o jogo (`fsync slow ms=745154`), e o ps5upload respondia `busy` desde 16:31:06. O "Erro no software do sistema" ao fechar é do `SceVoiceAndAgent` do console, não do jogo. Registros em `wt-4.12-adaptador-gc/build/qa-4.12c/travamento/`.

- **Não se repetiu** nas três lutas seguintes com os mesmos personagens e estágio, a última com o adaptador retirado e reposto. Nenhum `fsync slow` nem `busy` nelas (`rodada-2/`).
- **Driver do adaptador: não descartado, sem prova contra ele.** Não há erro dele no log, e um `fsync slow` de 33,7 s já tinha aparecido às 08:30, antes de o driver existir (`wt-2.8-jogo/build/qa-4.9/cal.klog`, linha 1682).
- **Outros suspeitos:** o ProsperoSunshine com o Moonlight, abertos no congelamento e também no travamento das 00:35 (`toolchain.md`, seção 6), e o `kstuff`.
- **Se voltar:** não fechar o jogo; anotar a hora e se o ps5upload responde. O teste seguinte é a mesma luta sem o Moonlight e, depois, sem o adaptador.

## Fase 0: planejamento

- [x] Inventário, Horizon, precedentes, toolchain, portão gráfico
- [x] Arquitetura, regras, papéis, backlog
- [x] Fork público no GitHub, pedido da pessoa responsável em 2026-12-30: `github.com/Janthor/EmissaryRecomp-PS5`, com o histórico completo, a `ps5` como branch padrão, sem release. O remoto dele aqui é o `fork`; o `origin` é o projeto original. Atualizar o fork só quando ela pedir, e só a `ps5`
- [x] Triângulo confirmado na TV (2026-12-28)

## Fase 1: base PC

Saída: uma partida completa no PC, vanilla e P+ com code variants.

| | ID | Tarefa | Papel | Dep. | Pronto quando |
|---|---|---|---|---|---|
| [x] | 1.1 | Fornecer dump RSBE01 rev 1 ou 2 | responsável | | A imagem está no PC, fora do git |
| [x] | 1.2 | Build vanilla no PC, medindo tempo, RAM e tamanho do ELF | qa | 1.1 | `toolchain.md` seção 4 tem os números. 2026-12-28 |
| [x] | 1.3 | Partida completa no PC | responsável + qa | 1.2 | Partida termina e o log não tem erro novo. 2026-12-28: uma luta do Classic, da seleção ao resultado, a 60 fps; a pessoa responsável não viu defeito |
| [x] | 1.4 | Gravar um replay vanilla com checksum por frame | qa | 1.3 | Duas execuções no PC dão os mesmos checksums. 2026-12-29: 3 iguais em 9838 retraces (`toolchain.md`, seção 4) |
| [x] | 1.5 | Spec de code variants do P+ 3.2.1 e build com ela (`planos/1.5-pplus.md`) | dev-plataforma | 1.2 | Instruções interpretadas por frame caem como em `docs/performance.md`. 2026-12-29: de 201,8 mil para 8,6 mil por quadro (96%), com os mesmos hashes |

## Fase 2: boot sem vídeo

Saída: o klog mostra o loop principal do jogo rodando.

A 2.3 e a 2.4 são um só título, `ps5/tests` (`PPSA99413`). A 2.6 e a 3.1 andam juntas: a 2.6 mexe em `ps5/src/`, `ps5/sce_sys/` e no fim do `ps5/tools/build.sh`; a 3.1, em `ps5/sdl/`, `ps5/patches/` e nas opções do SDL em `ps5/cmake/ps5-title.cmake`.

A 2.7 está parada: o script dela (`ps5-2.7-testes`, em `wt-2.6-cola`, fora de `ps5`) lança um título por teste, e o limite é de 3 lançamentos por sessão de console (`toolchain.md`, seção 6). Para retomar, juntar os testes num título só, como em `ps5/tests/jit_suite.cpp`.

A 2.7 usa os 26 títulos do `ps5/tools/build.sh`. Previsto, lido no código: `gecko_handler` abre um arquivo por caminho do PC, os testes que usam `/tmp` podem falhar e as variantes por variável de ambiente precisam do `env.txt` da 2.6.

| | ID | Tarefa | Papel | Dep. | Pronto quando |
|---|---|---|---|---|---|
| [x] | 2.1 | `ps5/tools/setup.sh`: revisões fixas, zlib com espelho, `compiler-rt` sem AVX-512 | dev-plataforma | | Monta tudo do zero em pasta vazia. 2026-12-30: 2 min 6 s, com as revisões e os hashes certos; nenhum título foi compilado com a pasta nova |
| [x] | 2.2 | `ps5/tools/check-elf.sh`: recusar AVX-512 fora do BLAKE3 | dev-plataforma | | Reprova o ELF ruim e aprova o bom. 2026-12-28: `test-check-elf.sh` passa |
| [x] | 2.3 | Teste de fibras: título mínimo com o libco do runtime | dev-plataforma, qa | 2.1 | Um milhão de trocas no 14.42, ou plano B aplicado. 2026-12-28: 19,3 ms, 3 rodadas |
| [x] | 2.4 | Teste de memória: `mkw_lean_window_tests` sobre `ps5_shm` e `ps5_vrange` | dev-plataforma, qa | 2.1 | Passa no 14.42, espelhos da MEM1 compartilhados. 2026-12-28: 3 rodadas |
| [x] | 2.5 | `MKW_PLATFORM_PS5` no CMake; runtime e Aurora compilam sem o jogo | dev-plataforma | 2.1 | `ninja` termina; testes do PC sem falha nova. 2026-12-28: `ps5/tools/build.sh` do zero, 26 títulos; PC em 61 de 67 |
| [x] | 2.6 | Cola `ps5/src`: startup, caminhos em `/app0`, log no klog e em arquivo, `env.txt` | dev-plataforma | 2.5 | Título sobe e escreve o log. 2026-12-29: 2 rodadas |
| [~] | 2.7 | Testes do runtime que não usam o jogo, rodando no console | qa | 2.3, 2.4, 2.6 | Mesma linha de base do PC |
| [x] | 2.8 | Ligar o jogo; medir ELF e memória livre no `main` | dev-plataforma, qa | 1.2, 2.6, 3.1 | O loop principal aparece no klog. 2026-12-29: chega ao menu principal; 208 MiB de flexível livres |
| [x] | 2.9 | Log por thread própria e NAND sem descarga a cada gravação | dev-plataforma, qa | 2.8 | O save é criado do zero no console e o menu fica a 60 fps. 2026-12-29: save em cerca de 4 s, menu a 60,0 fps, luta 1 contra 1 a 59,9 fps, saída limpa. ctest do PC na `668f44a`: 61 de 67, as 6 falhas de sempre. Falta a sonda nova (`ps5/src/proof.cpp`) |

## Fase 3: imagem

Saída: menu principal na tela.

| | ID | Tarefa | Papel | Dep. | Pronto quando |
|---|---|---|---|---|---|
| [x] | 3.1 | Driver SDL de vídeo e patch de conformidade | dev-graficos | 2.5 | `SDL_CreateGPUDevice` devolve um dispositivo no console. 2026-12-28 |
| [x] | 3.2 | Triângulo por SDL_GPU | dev-graficos, qa | 3.1 | Captura correta e 59,9 fps. 2026-12-28: 59,94 fps, 3 rodadas |
| [x] | 3.3 | Aurora com GLSL, SPIR-V e ACO no console; caches em `/app0/userdata` | dev-graficos | 3.2 | Segunda execução não recompila. 2026-12-29: 1876 shaders do cache, 0 compilados, na 3ª sessão do dia |
| [x] | 3.4 | Menu principal | dev-graficos, qa | 2.8, 3.3 | Captura igual à do PC. 2026-12-29: menu, seleção, luta e resultado sem diferença visível em 853x480 |

A 3.1 e a 3.2 também não dependem do dump.

## Fase 4: jogável

Saída: partida de 4 personagens a 60 fps em 1080p.

| | ID | Tarefa | Papel | Dep. |
|---|---|---|---|---|
| [x] | 4.1 | Driver SDL de joystick, DualSense como controle de GameCube (`planos/4.1-controle-e-som.md`). 2026-12-29: a pessoa responsável jogou, todos os botões certos | dev-plataforma | 2.8 |
| [x] | 4.2 | Driver SDL de áudio, junto com a 4.1. 2026-12-29: som limpo, pela pessoa responsável | dev-plataforma | 2.6 |
| [x] | 4.3 | Saves: gravar, fechar, reabrir. 2026-12-29: a sessão da pessoa responsável gravou `autosv0.bin` e `autosv1.bin`, e as aberturas seguintes os leram | dev-plataforma | 3.4 |
| [x] | 4.4 | Medir 4 personagens. 2026-12-29: 59,9 fps em 3x, a 60 e a 120, sem quadro lento depois da carga. `process CPU` de 12 a 13 ms por quadro mostrado, somando as threads. Sem tempo de GPU nem custo da TLS, que não estão no log; cenário padrão, não o mais pesado | qa | 4.1 |
| [x] | 4.5 | Otimizar o que a 4.4 mostrar: nada a fazer com estes números. Reabrir se um cenário pesado cair de 60 | orquestrador decide | 4.4 |
| [x] | 4.6 | Replay da 1.4 no PS5 com os mesmos checksums. 2026-12-29: estado do jogo, MEM2 e relógio iguais aos do PC em 9838 retraces, 2 rodadas. A MEM1 difere só no que se viu de uma imagem (`toolchain.md`, seção 4) | qa | 1.4, 3.4 |
| [x] | 4.7 | Gatilhos adaptativos com o clique do GameCube (`planos/4.7-gatilhos.md`), pedido da pessoa responsável. Aprovado no jogo pela pessoa responsável em 2026-12-29 | dev-plataforma | 4.1 |
| [x] | 4.8 | `build-game.sh` reaproveita a tradução quando nenhuma função nativa mudou. 2026-12-29: mudar uma função comum de `vi.cpp` leva 78 s, sem `dotnet`; a tradução inteira fica em 5,0 GB | dev-plataforma | 2.9 |
| [x] | 4.9 | Atraso do controle, pedido da pessoa responsável (`planos/4.9-atraso.md`). 2026-12-29: de até 150 ms crescentes para 14,7 ms fixos entre o quadro pronto e a tela, em 3x. Aprovado pela pessoa responsável | dev-plataforma | 4.8 |
| [x] | 4.10 | Saída acima de 1080p, 120 Hz e VRR, pedido da pessoa responsável (`planos/4.10-120hz-vrr.md`). 2026-12-29: Brawl a 120 quadros por segundo com VRR, movimento e atraso aprovados pela pessoa responsável. 1440p e 4K a 120 e 1080p a 60 também abrem. Padrão: 60 FPS e tela de 60 Hz | dev-graficos | 4.4, 4.9 |
| [x] | 4.11 | Menu de opções do PS5: tirar o que é do PC, incluir gatilhos e tela, pedido da pessoa responsável (`planos/4.11-menu.md`). Menu e save state aprovados no console em 2026-12-29, e as opções de tela aparecem na aba Graphics | dev-plataforma | 4.7, 4.8, 4.10 |
| [x] | 4.12 | Adaptador de controle de GameCube, pedido da pessoa responsável (`planos/4.12-adaptador-gamecube.md`). 2026-12-29: 250 pacotes por segundo sem erro; a pessoa responsável jogou duas lutas de Project+ a 59,9 fps e tirou e pôs os dois cabos em luta, sem botão preso. Um congelamento sem causa conhecida na primeira tentativa ("Retomar daqui"). Falta medir o atraso e usar mais de uma porta | dev-plataforma, qa | 4.1 |

A Fase 4 terminou em 2026-12-29, com a ressalva do cenário pesado na 4.4. O jogo de PC recompilado inteiro da `5309605` dá o mesmo replay da referência nas 4 colunas (405 s de build, pico de 5,6 GB). Em andamento: 5.1 a 5.3, numa rodada só.

Defeito visto e não investigado: com `Frame interpolation` em PREDICT, falha de imagem na tela de resultados quando o Diddy Kong vence (pessoa responsável, 2026-12-29). Ela supõe que aconteça também no PC. Conferir lá antes de tratar como do port.

Para a 4.6: as variáveis de `ps5/tests/replay.sh` entram pelo `/app0/env.txt`, com `userdata` nova, o mesmo `Config.toml` e o mesmo `setting.txt`. O DualSense não pode alimentar a porta 1. O relógio do roteiro começa quando o cartão de abertura sai: se a diferença aparecer já nos menus, conferir isso primeiro.

## Fase 5: mods

Saída: partida de P+ a 60 fps, sem divergência de checksum contra o replay.

- [x] 5.1 SD virtual em `/app0/userdata`: o P+ abre e luta a 59,9 fps com 2 lutadores, só com o interpretador
- [ ] 5.2 P+ 3.2.1 com code variants (suspensa: com o JIT ligado não rendem nada no PC, `planos/6.7j-variants.md`)
- [ ] 5.3 Medida e checksum contra o PC
- [x] 5.4 Gerenciador de mods na tela inicial, antes de o jogo abrir, pedido da pessoa responsável (`planos/5.4-gestor-de-mods.md`). 2026-12-29: Brawl, Project+, P+Ex, Minus e um mod de arquivo escolhidos e jogados no console; cada jogo com as próprias cheats
- [x] 5.5 Mods de teste: P+Ex, Brawl Minus e um mod de arquivo. 2026-12-29: o save passa de um para outro no PC e no console; os três pacotes lutam a 59,9 fps com 2 lutadores

## Fase 6: online

Saída: 10 partidas PS5 contra PC sem dessincronizar.

- [~] 6.1 `net_socket.cpp` no PS5: UDP, resolução de nomes, IP local, broadcast (`planos/6.1-rede.md`, `wt-6.1-rede`). Primeiro, um título que mede cada peça no console
- [ ] 6.2 Lockstep em LAN
- [ ] 6.3 Matchmaker sem `popen("curl")`
- [x] 6.4 Medir o custo do rollback por distância (`planos/6.4-custo-rollback.md`): 20,6 ms para voltar 3 quadros no P+ (distância 4 do teste), contra 16,7 disponíveis
- [~] 6.7 Descobrir por que o quadro refeito é 3,6 vezes mais lento no PS5 que no PC, e baixar (`planos/6.7-velocidade.md`)
- [ ] 6.5 Rollback com o core do Brawl Online. O código é público (`github.com/sarahkittyy/brawlonline.net`), mas o `consultor` não achou a licença da pasta `core/`: resolver antes de copiar qualquer coisa
- [ ] 6.6 Falar com quem mantém o Brawl Online antes de usar os servidores deles

## Fase 7: acabamento

Saída: instalação limpa em outra máquina.

- [ ] 7.1 Suspender, retomar, botão PS e saída limpa
- [ ] 7.2 Instalador que compila a partir do disco de cada pessoa
- [ ] 7.3 Ícone e arte próprios
- [ ] 7.4 Revisão de licenças

## Para enviar ao upstream

- Os 6 testes desatualizados de `toolchain.md`, seção 3.
- O link sem o core do Brawl Online (`7573213`, `toolchain.md`, seção 4).
