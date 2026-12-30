# Arquitetura do port PS5

Decisões da Fase 0, de 2026-12-28. Detalhe e evidência nos documentos citados: `inventario.md`, `horizon.md`, `precedentes.md`, `toolchain.md`, `gpu-gate.md`.

Cada decisão tem um estado:

- **Provada:** rodou no FW 14.42.
- **Decidida:** a escolha está feita com base em leitura; falta testar no console.
- **Aberta:** depende de um teste; o plano B está escrito.

## 1. Visão geral

```
 tradutor (C#, no PC)          código do jogo em C++  ─┐
                                                       │
 wiicompiled/runtime   HLE, memória lean, interpretador, rollback
 wiicompiled/aurora    GX -> SDL_GPU (Vulkan)          │  um só ELF, ligado
                                                       │  estaticamente
 ps5/                  cola, SDL PS5, empacotamento   ─┤
 PS5_Vulkan / Mesa     RADV estático                   │
 libps5platform        memória direta, threads, klog  ─┘
                                                       ↓
                       título instalado: /data/homebrew/<TITLE_ID> = /app0
```

O PS5 é x86-64, então o C++ traduzido é o mesmo do PC. O port troca só o que toca o sistema.

## 2. Decisões

### 2.1 Gráficos: RADV estático sob o SDL_GPU (provada com um triângulo; falta o Aurora)

O Aurora continua igual. O driver de vídeo `ps5/sdl/SDL_ps5video.c` entrega a superfície por `VK_KHR_display`. Em 2026-12-28, um triângulo só com a API do SDL_GPU rodou no 14.42 a 59,94 fps (`planos/3.1-video-sdl.md`).

- O driver veio do PS5_WindWakerHD (Zlib). É um driver SDL completo, melhor que o enxerto no driver dummy que o Switch usa. O nome dele é `ps5`.
- O driver cria a própria superfície. O RADV informa resolução nativa de 3840×2160 em qualquer TV (`wsi_common_videoout.c`), e `SDL_Vulkan_Display_CreateSurface` renderizaria em 4K. A swapchain tem o tamanho do modo.
- FIFO é o único modo de apresentação.
- Os patches no SDL 3.4.4 do Aurora, com o que aceita driver sem versão de conformidade, estão em `AuroraSDL3Patches.cmake` e não mudam o SDL do PC.

Não fazer backend AGC. Só reabrir se o RADV for o gargalo medido.

### 2.2 Memória do guest: janela lean sobre memória direta (provada)

`MKW_LEAN_MEMORY=ON`, `MKW_FLAT_MEMORY=OFF`, `MKW_LEAN_DIRTY_MARKS=ON`, `MKW_JIT=ON`.

- **Escritas são detectadas por software.** Nem os mods nem o rollback precisam de `mprotect` com tratamento de falha (`inventario.md`, seção 3).
- **Não usar o caminho POSIX.** `shm_open` cobra cada vista da memória flexível, e só há cerca de 403 MiB livres. A soma de pior caso não cabe.
- `Reserve`, `Commit`, `MapSharedViews` e `Protect`, em `lean_window.cpp`, têm um ramo PS5 sobre `ps5_vrange_*` e `ps5_shm_*` da `libps5platform`; `MapShared` usa essas. Em 2026-12-28, `mkw_lean_window_tests` passou no 14.42, com os espelhos da MEM1 compartilhados. Em 2026-12-29 o jogo rodou sobre ela até o menu principal.
- Memória direta liberada volta com o conteúdo antigo. Zerar sempre ao obter.
- Os espelhos da MEM1 precisam ser vistas da mesma memória, como no PC. Não copiar o comportamento do Switch, que não os compartilha.

### 2.3 Orçamento de memória (decidida)

| Origem | Disponível | Quem usa |
|---|---|---|
| Direta | 12 GiB | janela do guest, heap (`malloc`), RADV, pilhas de threads e de fibras |
| Flexível | 448 MiB, cerca de 403 livres | imagem do ELF e o que o sistema exigir |

O `param.json` pode pedir até 1 GiB de flexível (`kernel.flexibleMemorySize: 1073741824`); a diferença sai da direta. O PS5_WindWakerHD e o título do portão gráfico pedem assim. Fonte: comentário do `new-title.py` do PS5_VulkanTemplate; o efeito não foi medido por nós. O título do portão abriu com 1 GiB no 14.42, mas as notas da `1.0.0-rc.3` do ProsperoSunshine dizem que o 13.42 recusa esse valor com `CE-105773-3` e aceita 512 MiB. Se o port for distribuído para outros firmwares, conferir.

O ELF contém todo o código traduzido. No PS5, a imagem vanilla na memória tem 246,8 MiB. Medido no 14.42 em 2026-12-29, ao entrar no `main` do jogo: 208 MiB livres de flexível e 12254 MiB de direta. Com code variants a imagem será maior; conferir na Fase 5 se ainda cabe.

### 2.4 Fibras (provada)

O libco x86-64 que o runtime já traz, sem mudança; `host_context.cpp` só ganhou `MKW_PLATFORM_PS5` nas guardas e a pilha própria do PS5. O console aceita o `mprotect(RX)` que o libco pede uma vez, então o plano B (a troca num `.S` próprio) não foi preciso.

- Medido no 14.42 em 2026-12-28, três rodadas de `ps5/tests`: 1.000.000 de trocas em 19,3 ms (cerca de 19 ns cada) e 2000 fibras criadas e destruídas.
- Cada fibra pede 8 MiB (`fiber_manager.cpp:276`). No PS5 essa pilha sai da memória direta, inteira na criação, com 64 KiB de guarda abaixo dela. Criar uma custa 1,5 ms, contra 0,03 ms no PC. Só importa se o jogo criar threads durante a partida; conferir na 4.4.

### 2.5 Título instalado, com tudo em `/app0` (provada)

- O jogo roda como título na home, montado pelo ShadowMountPlus. Não como payload pelo elfldr.
- `/app0` é a pasta do título e aceita escrita. Imagem do disco, saves, SD virtual, cache e logs ficam nela.
- Isso evita pedir privilégio para ver `/data`, que exigiria mais um payload residente.
- O console não aceita caminho relativo (`stat` devolve EINVAL). `ps5/src/shims.c` resolve todos a partir de `/app0`, a mesma pasta que o nosso `getcwd` responde.

```
/app0/eboot.bin
/app0/sce_module/libc.prx      gerado de fonte aberta
/app0/sce_sys/                 param.json e ícone próprios
/app0/disc/                    imagem RSBE01 da própria pessoa
/app0/userdata/                Config.toml, NAND, saves, SD virtual, caches, logs
/app0/env.txt                  opcional, linhas NOME=valor para diagnóstico
```

Title ID: `PPSA99412`. Não aparece em nenhum dos projetos de referência; o QA confere no console antes do primeiro registro.

### 2.6 Ponto flutuante e determinismo (decidida)

O netplay exige que PS5 e PC calculem igual.

- Mesmas flags de ponto flutuante do PC e `MKW_HOST_ISA=v3`. Não usar `-march=znver2`.
- O Clang para PS5 não aceita `preserve_all`. O código traduzido usa a convenção comum nas chamadas frias: o resultado é o mesmo, com mais registradores salvos nos trechos quentes. O custo não foi medido (tarefa 4.4).
- MXCSR em 0x1f80 em toda thread. O CRT do PS5_Vulkan já faz isso; o boot confere e aborta se vier diferente. A comparação ignora os 6 bits baixos, que só registram exceções já ocorridas e não mudam o cálculo.
- `localeconv` do console devolve ponto decimal vazio. Usar o substituto da `libps5platform`.
- Critério: o mesmo replay, no PC e no PS5, dá os mesmos checksums por frame.

### 2.7 Threads (decidida)

- Contar 13 CPUs, não 16. `hardware_concurrency()` mente (`inventario.md`, risco 9). O `sysconf` do título passa pelo `ps5_sysconf`, que responde 13; não conferido no console.
- `pthread_create` passa pela `libps5platform`: pilha de 2 MiB em memória direta, em vez de 64 KiB. A thread principal do título também tem 2 MiB; no PC, o jogo usa 136 KiB dela.
- A thread do jogo não escreve no klog nem em arquivo de log: uma linha de 80 bytes custa 3,45 ms no klog e 0,75 ms no arquivo (`precedentes.md`, seção 2.11). Uma thread própria faz as duas coisas.
- As CPUs 2k e 2k+1 são o mesmo núcleo, e a 12 fica sozinha. As CPUs 0 a 7 dividem um L3 de 4 MiB, e as 8 a 12, outro. Uma linha de cache vai e volta em 58 ns dentro do grupo e em 470 ns entre grupos. Fixar threads funciona, de 0 a 12. Medido em 2026-12-29.
- TLS é nativa em todo título desde 2026-12-29 (`ps5/tools/title.ld`, conferida por `check-tls.py`). A emulada do SDK custava cerca de 4 ns por acesso; a troca baixou o quadro refeito do P+ em 7,6% (6.7). RADV, `libc++abi` e `libps5platform` continuam com a emulada. O alinhamento máximo é 32 bytes: acima disso o console recusa o título.

### 2.8 Mods com o JIT do runtime (provada)

O JIT que o runtime já traz (`docs/jit-design.md`) roda no console, em memória direta RWX, e fica ligado por padrão; `BRAWL_JIT=0` volta ao interpretador. Não exige recompilar por mod. Medido no 14.42 em 2026-12-29, com o P+: 12% a menos no quadro refeito e os mesmos hashes do PC em 600 quadros. A compilação tem um teto de 2000 µs por quadro mostrado (`BRAWL_JIT_BUDGET_US`; 0 desliga), porque sem ele um rollback podia compilar 196 blocos num quadro só: o pior quadro refeito caiu de 19,64 para 7,66 ms (`planos/6.7-velocidade.md`, passo d4).

Se o console não der memória executável, o jogo segue no interpretador. As code variants (`-DCODE_VARIANTS`) continuam possíveis, mas com o JIT ligado não rendem nada no PC (`planos/6.7j-variants.md`). O alvo Switch força `HZS_VANILLA=1` (`horizon.c:990-994`) e não serve de precedente para mods: no PS5, mods são território novo.

### 2.9 Rede (decidida, Fase 6)

Sockets BSD. O `ps5_getaddrinfo` da camada só devolve erro, então a resolução de nomes é nossa, provavelmente sobre o `sceNetResolver` (`planos/6.1-rede.md`). A troca de `popen("curl")` no matchmaker fica para a Fase 6. A rede do Switch não é caminho testado.

### 2.10 O que fica desligado

Updater, Discord, launcher externo, D3D12, Wii Remote por Bluetooth, huge pages, `music_attenuation`.

## 3. Onde fica cada coisa

```
ps5/
  cmake/       toolchain e receita de link (chama a radv-link.sh do PS5_Vulkan)
  src/         cola: startup, caminhos, janela lean, log, ciclo de vida
  sdl/         drivers SDL de vídeo, áudio e joystick
  patches/     patches em dependências de terceiros
  sce_sys/     param.json e ícones próprios
  tools/       setup, build, verificação do ELF, envio
```

No runtime e no Aurora:

- `MKW_PLATFORM_PS5`: comportamento só do PS5.
- `MKW_PLATFORM_CONSOLE`: Switch ou PS5. Usar só onde os dois fazem o mesmo; a lista está em `horizon.md`, seção 5.
- `__linux__` não existe no alvo PS5. Ele define `__FreeBSD__`, `__unix__` e `__PROSPERO__`.

O toolchain usa o `prospero.cmake` do fork do SDK, em vez de copiar o `Horizon.cmake`.

## 4. Licenças

O título é GPLv3. Antes de copiar um arquivo, consulte `precedentes.md`, seção 5, e mantenha o cabeçalho original. Não copiar nada do mkwii-ps5 sem decisão do orquestrador, porque é GPL-3.0-only. Não usar módulo da Sony extraído do console.

O binário contém código do jogo e nunca é distribuído.

## 5. Questões abertas, em ordem de risco

| # | Pergunta | Quem responde | Fase |
|---|---|---|---|
| 1 | O build traduzido cabe e carrega como título? | Respondida: sim (2.3) | 2 |
| 2 | O libco funciona sem mudança? | Respondida: sim (2.4) | 2 |
| 3 | A janela lean com espelhos monta em memória direta? | Respondida: sim (2.2) | 2 |
| 4 | O SDL_GPU aceita este RADV e cria a swapchain? | Respondida: sim (2.1) | 3 |
| 5 | O Zen 2 sustenta 60 fps com 4 personagens? | Medida | 4 |
| 6 | E com mods, sem JIT? | Respondida para o P+ com 2 lutadores: sim, só com o interpretador (`planos/1.5-pplus.md`) | 5 |
| 7 | E reexecutando frames no rollback? | Respondida: ainda não. Voltar 3 quadros no P+ levava 20,4 ms e leva 14,2 na mediana, com a TLS nativa, o JIT, o som segurado e o desenho mais leve dos refeitos, que ainda não é o padrão; o p99 é 18,6, contra 16,7 disponíveis (`planos/6.7-velocidade.md`) | 6 |
| 8 | Como tratar suspender, retomar e botão PS? | Teste | 7 |
