# Precedentes: mkwii-ps5 e PS5_Dusklight

Pesquisa de 2026-12-28. Só leitura de código e documentação; nada foi compilado nem executado.

Siglas usadas nas referências:

- `M/` = `ref/mkwii-ps5/`
- `D/` = `ref/PS5_Dusklight/`
- `V/` = `ref/PS5_Vulkan/`
- `P/` = `ref/PS5_PayloadSDK/platform/`
- `WW/` = `ref/WindWakerHD/`
- `F/` = `ref/faceship-ps5/` (`6e56579`) e `FB/` = `ref/faceship-base/` (`5ef26a5`), Super Mario Galaxy 2
- `G1/` = `ref/PS5_MarioGalaxy/` (`0444596`), Super Mario Galaxy
- `E/` = `EmissaryRecomp/wiicompiled/`

## 1. Resumo

| Item | mkwii-ps5 (`5715a13`) | PS5_Dusklight (`0013f3c`) |
|---|---|---|
| Base | WiiCompiled `209405d` (`M/sources.lock.json`) | Dusklight `cc279a3` (submódulo, não baixado na cópia local) |
| Outras bases | ps5link-sdk `ea771e5`, SharpProspero `9220876` (mesmo arquivo) | Dawn e SDL3 nas revisões que o Aurora fixa; SDK `611893f` (`D/ps5/tools/setup-sdk.sh:22`) |
| Renderizador | Backend AGC próprio, shaders pré-compilados `.sb` | Aurora sobre Dawn (WebGPU), sobre RADV, superfície `VK_KHR_display` |
| Início | Título `PPSA99611` em `/data/PPSA99611`, via `manual.lst` do ShadowMountPlus | Título `PPSA99305` em `/data/homebrew/`, via ShadowMountPlus |
| Payload auxiliar | ELF só para `chmod 755` (`M/ps5/release/README-test-final.md:92-94`) | Nenhum para jogar; `run.sh` usa o payload de controle do PS5_Vulkan |
| SDK e build | Sem SDK: sysroot próprio (cabeçalhos FreeBSD 9.3), libc++ própria, linker C# do SharpProspero, scripts PowerShell no Windows | Fork do payload SDK do Mihawk, receita de link do PS5_Vulkan, bash no Linux, LLVM 22 (`D/README.md:144`) |
| Build limpo | Não validado (`M/docs/BUILDING.md:35`) | README descreve um comando (`ps5/tools/build.sh`); não testado aqui |
| Licença | GPL-3.0 (`M/LICENSE`); parte dos arquivos sem SPDX | Arquivos próprios MIT/Zlib; título compilado GPL-3.0 (`D/LICENSING.md`) |

Tamanho da camada PS5 (linhas contadas com `wc -l`, inclui comentários e linhas em branco):

| mkwii-ps5 | Linhas | PS5_Dusklight | Linhas |
|---|---:|---|---:|
| `ps5/runtime` | 2552 | `ps5/src` | 699 |
| `ps5/gpu` | 6112 | `ps5/sdl` | 467 |
| `ps5/input` | 706 | `ps5/nod` (621 são o cabeçalho do nod) | 1220 |
| `ps5/sdl` | 247 | `ps5/tools` | 825 |
| `ps5/cmake` | 371 | `ps5/cmake` | 117 |
| `ps5/*.ps1` | 2541 | `ps5/patches` | 738 |
| `ps5/tests` + `diagnostics` | 9806 | `ps5/stage1` | 214 |
| `ps5/patches` (série histórica) | 8451 | | |
| `patches/` + `dependency-additions` | 8326 | | |

Secundários: `dusklight-ps5` (`bc89164`, CC0 na raiz, `ps5/` MIT, cerca de 2,6 mil linhas), `WindWakerHD` (`923c482`), `PS5_Vulkan` (`7f492b4`), `PS5_PayloadSDK` (`88d6e41`), `PS5_Mesa` (`1ba9874`).

## 2. Áreas

### 2.1 Toolchain e link

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| Alvo de compilação | `x86_64-unknown-freebsd9.3` com sysroot próprio (`M/ps5/cmake/ps5-cxx.cmake:14-16`) | `toolchain/prospero.cmake` do SDK (`D/ps5/tools/build.sh:32`) | Toolchain do SDK, como o Dusklight | GPL-3.0 no SDK |
| Link | Linker C# (`M/ps5/Build-GameExecutable.ps1:34`), com 5 patches | `CMAKE_CXX_LINK_EXECUTABLE` troca o link por script (`D/ps5/cmake/ps5-game.cmake:115`) | `V/tools/radv-link.sh` | GPL-3.0-or-later |
| RADV no link | Não usa | `--whole-archive` do arquivo RADV (`V/tools/radv-link.sh:33`) | Igual | Dispatch do Mesa usa referências fracas |
| libc ausente no console | Stubs gerados e substitutos próprios | `--defsym=nome=ps5_nome` (`V/tools/radv-link.sh:56-97`) e `ps5dl_*` (`D/ps5/tools/link-title.sh:86`) | Camada `libps5platform` mais um `shims.c` nosso | Import nulo salta para o endereço 0 |
| Import nulo passa no link | Auditoria `Inspect-GameLink.ps1` (`M/ps5/Build-GameExecutable.ps1:15-18`) | O link falha se sobrar import que nenhum módulo exporta (`D/ps5/tools/link-title.sh:109-111`) | Copiar essa verificação | MIT |
| Construtores em ordem inversa | Não verificado | Launcher remove `-fno-use-init-array` (`D/ps5/cmake/ps5-game.cmake:29-30`, `D/ps5/tools/cc-init-array.sh`) | Copiar; temos registro por inicialização estática | MIT |
| `std::jthread` na libc++ do SDK | libc++ própria | `-fexperimental-library` (`D/ps5/cmake/ps5-game.cmake:33`) | Conferir a versão da libc++ do SDK fixado | |
| Flags de CPU | `-march=x86-64-v3 -ffast-math` (`M/ps5/cmake/RuntimeObjects.cmake:26`) | Padrão do toolchain | `-march=znver2`, como o WindWaker (`WW/README.md`, "How it works"); manter nossas regras de FP | |

### 2.2 Entrada e empacotamento do título

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| Código antes do `main` | CRT do próprio linker | Construtor: klog, esconde splash, `XDG_DATA_HOME=/app0/userdata` (`D/ps5/src/startup.c:14-25`); CRT `V/tooling/native/app_crt.cpp` | Modelo do Dusklight | O CRT liga o modo IEEE (PS5 inicia com FTZ/DAZ) |
| Sair do jogo | `sceLncUtilKillApp` do próprio título (`M/ps5/runtime/title_lifecycle.h:14-22`); `exit` e `LoadExec` falharam lá | `sceSystemServiceLoadExec("exit")` e laço (`D/ps5/src/platform.c:82-89`) | `LoadExec`; se falhar no 14.42, o método do mkwii | `exit` gera relatório de crash |
| `param.json` | Parte do exemplo do SharpProspero (`M/ps5/Package-Game.ps1:36-40`) | Arquivo próprio, `flexibleMemorySize` 1 GiB (`D/ps5/sce_sys/param.json:23`) | Copiar o do Dusklight e trocar IDs | MIT |
| Versão de firmware | Uma variante por firmware, até 12.70 (`M/docs/firmware-variants.json`) | `sdkVersion` zerado (`D/ps5/sce_sys/param.json:38`) | Zerado; nenhuma variante do mkwii cobre o 14.42 | |
| `libc.prx` | Extraído de um jogo do console (`M/docs/LIBC_EXTRACTION.md:5-15`) | Gerado pelo PS5_Vulkan (`D/ps5/tools/link-title.sh:44`) | **PS5_Vulkan, `make libc`** | Ver seção 5 |
| Assinatura | SELF via SharpProspero (`M/ps5/Build-GameExecutable.ps1:37`) | `ps5-native-tool self --sign --magic 0x1D3D154F` (`D/ps5/tools/link-title.sh`, fim) | A do PS5_Vulkan | |
| Ícone | | ShadowMountPlus não registra sem `icon0.png` e ignora o título após 2 falhas (`D/README.md:107-108`) | Sempre enviar o ícone junto | |

### 2.3 Memória do guest

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| Espaço do guest | Reserva 4 GiB em `0x20_0000_0000` e mapeia aliases de memória direta, página de 16 KiB (`M/ps5/runtime/guest_memory_ps5.cpp:17-70`) | Não se aplica (jogo nativo) | Ver abaixo | GPL-3.0, sem SPDX |
| Página de 16 KiB | Todo acesso passa por tabelas (`guest_flat_memory_ps5.cpp:15`; patch `wiicompiled-ps5-memory-policy.patch`) | | Modo lean, sem guard de página | |

O nosso runtime usa por padrão `MKW_LEAN_MEMORY` (`E/runtime/CMakeLists.txt:96`): janela de 1 GiB mascarada, com views. No PS5 há três pontos:

- `Reserve` usa `mmap` sem endereço (`E/runtime/src/lean_window.cpp:137`). No console, mapeamento sem endereço cai na janela da GPU (`P/docs/PROBE.md`, "Executable code in direct memory"), e memória anônima conta na flexível (`WW/ps5/src/guestmem_ps5.cpp:1-12`).
- `MapSharedViews` usa `memfd_create` só com `__linux__` (`lean_window.cpp:153`); no PS5 cairia em `shm_open` (`:162`). Usar `ps5_shm` ou `ps5_memfd_create` (`P/include/ps5platform/libc.h`).
- A view de escrita separada exige `hostPage == 4096` (`E/runtime/src/memory.cpp:1034`), então fica desligada no PS5. O alinhamento de 16 KiB dos offsets das views precisa ser conferido (não verificado).

Precedente melhor que o mkwii: WindWaker reserva com `ps5_vrange_reserve_at` e mapeia `ps5_shm` nas regiões usadas (`WW/ps5/src/guestmem_ps5.cpp:39-48`). Memória direta devolvida **não vem zerada** (`P/docs/PROBE.md:115`); zerar após mapear.

Atenção: a base flat do mkwii (`0x2000000000`) é o mesmo endereço do `PS5_HEAP_HINT` (`P/include/ps5platform/heap.h:51`).

### 2.4 Fibras e troca de contexto

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| Troca x86-64 SysV | 60 linhas de assembly; salva 6 registradores, MXCSR e x87 (`M/ps5/runtime/context_x86_64.S:10-56`) | Não tem fibras | Primeiro testar o libco que já temos; assembly do mkwii como reserva | GPL-3.0, sem SPDX |
| Pilha | `sceKernelMapFlexibleMemory` mais guard de 16 KiB (`host_context_ps5.cpp:94-110`) | | **Memória direta**, não flexível | |

No nosso lado, cada thread do guest tem pilha de 8 MiB (`E/runtime/src/fiber_manager.cpp:276`), alocada com `mmap` anônimo (ramo libco de `E/runtime/src/host_context.cpp`, a partir da linha 382). A flexível padrão é de 448 MiB (`P/docs/PROBE.md:24`), 1 GiB com o `param.json` do Dusklight. O WindWaker travou porque a 17ª thread com pilha de 64 MiB não foi criada (`WW/ps5/src/guestmem_ps5.cpp:81-83`). Tirar as pilhas de memória direta.

O ramo libco é selecionado por `__linux__` ou macOS x86-64 (`host_context.cpp:28`); o PS5 precisa entrar nele ou ganhar um ramo. Com Clang, o `libco.c:1-7` força `LIBCO_MPROTECT`: o código de troca fica em dados somente leitura e `co_init` pede `mprotect(RX)` uma vez (`amd64.c:104-114`). Se o console aceita isso numa página da própria imagem: não testado. O assembly do mkwii evita a questão.

### 2.5 Threads e TLS

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| Pilha padrão de 64 KiB | Não verificado | `--wrap=pthread_create` dá 2 MiB de memória direta (`V/tools/radv-link.sh:39`; `P/src/threads.c`) | Igual | GPL-3.0-or-later |
| Afinidade | Arquivo `placement.txt` para diagnóstico (`M/ps5/runtime/thread_placement_ps5.cpp`) | Não tem | Modelo do WindWaker: um núcleo para o guest, um para render (`WW/ps5/src/threads_ps5.cpp:30-39`) | MIT |
| TLS | TLS nativa, sem `-femulated-tls` (`M/ps5/cmake/ps5-cxx.cmake:14-21`). O `link_tls_check` só inspeciona o ELF no PC; o teste de console é `ps5/tests/cpp_abi_native.cpp`, sem resultado registrado | TLS emulado do SDK | TLS emulado; custo de cerca de 3,4 ns por leitura (`P/docs/PROBE.md`, "Thread-local storage") | Temos 131 linhas com `thread_local` em `runtime/src`; medir o caminho quente |

A plataforma do Mihawk também corrige a ordem dos destrutores `thread_local` na saída da thread (`P/docs/PROBE.md`, "Thread exit").

### 2.6 Exceções e crash handler

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| Falhas de memória | Sem handler; acesso checado; falha nativa é fatal (patch `wiicompiled-ps5-runtime.patch`; `guest_flat_memory_ps5.cpp:172`) | Sem handler | Handler de SIGSEGV só para relatar; o modo lean não precisa recuperar falha | |
| Layout do `mcontext` | Considerado não verificado | | Usar o `sys/_ucontext.h` do fork: registradores ficam 48 bytes além do header original (`P/docs/PROBE.md:56`) | |
| Simbolizar | `crash_exception.txt` e logs por execução | klog mais `run-title.py` com o ELF (`D/ps5/tools/run.sh:23`); `-fno-omit-frame-pointer` | Modelo do Dusklight | |
| Falha em construtor | `setjmp` removido no PS5 (`wiicompiled-ps5-constructor-faults.patch`) | | Conferir `E/runtime/src/system_bridge.cpp` | |
| `std::terminate` | | `dusklight-ps5/ps5/crash.cpp:12` fecha via `LoadExec` | Copiar a ideia | MIT |

### 2.7 Gráficos e apresentação

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| API | AGC: `sceAgcInit` (`M/ps5/runtime/aurora_bootstrap_ps5.cpp:51`) | RADV ligado no título; `vk_icdGetInstanceProcAddr` direto (`D/ps5/patches/dawn.patch`, `VulkanFunctions.cpp`) | RADV | Mesa MIT |
| Superfície | VideoOut próprio | `VK_KHR_display`, dentro do Dawn (`dawn.patch`, `SwapChainVk.cpp`) | Driver SDL do **WindWaker**, que implementa `Vulkan_CreateSurface` (`WW/ps5/sdl/SDL_ps5video.c:26-62`) | Zlib |
| Driver de vídeo SDL | | Sem Vulkan; o build desliga `SDL_VULKAN` e `SDL_GPU` (`D/ps5/cmake/ps5-game.cmake`, lista `foreach(off ...)`) | **Não copiar** o do Dusklight | |
| RADV não conforme | | Não se aplica (Dawn) | **Estender o patch do Switch a `__PROSPERO__`** | Ver abaixo |
| Resolução | 1920x1080 | 1920x1080 por padrão; `SDL_PS5_DISPLAY` muda (`D/ps5/sdl/SDL_ps5video.c:21-30`) | Igual | |

O RADV do PS5 declara `conformanceVersion` 0.0.0.0 (`ref/PS5_Mesa/src/amd/vulkan/radv_physical_device.c:2481`). O SDL_GPU recusa esse driver. O nosso Aurora já contorna isso só para `__SWITCH__` (`E/aurora-main/cmake/AuroraSDL3Patches.cmake:212-222`). Sem estender o patch, não há device no PS5.

Se o SDL_GPU exige extensões ou features que o RADV do PS5 não tem: não verificado. Nenhum dos ports lidos usa SDL_GPU no PS5.

### 2.8 Compilação de shaders e cache

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| Geração | 4 binários `.sb` carregados no boot (`aurora_bootstrap_ps5.cpp:48-49`); sem interpolação nem fila (`aurora_timing_ps5.cpp:47-53`) | Tint e ACO no console | Nosso caminho: glslang para SPIR-V (`E/aurora-main/lib/gpu/shader.cpp:341`), ACO no console | Exige glslang compilado para o PS5 |
| Cache | Não há | Cache de pipelines do Aurora; reuso após reinício não verificado pelo autor (`D/README.md`, Status) | O nosso `vulkan_pipeline_cache.bin` (`E/aurora-main/lib/gpu/gpu.cpp:2145`) | |
| Primeira vez | | Objeto pode aparecer um quadro atrasado (`D/README.md:40`) | Aceitar; já temos pré-aquecimento | |

### 2.9 Áudio

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| Driver SDL3 | AudioOut 48 kHz S16 estéreo, bloco 1024, buffer duplo, volume (`M/ps5/sdl/audio_ps5.c:38-51`) | Bloco 256 (`D/ps5/sdl/SDL_ps5audio.c:22,60`) | Dusklight, mais simples e com licença Zlib | mkwii: GPL-3.0-only |
| Contagem de subsistema | Patch `wiicompiled-audio-ownership.patch` | | Não aplicar; o nosso `audio_backend.cpp` já equilibra (`:209`, `:286-318`) | |

O Dusklight declara que ninguém confirmou como o som soa (`D/README.md`, Status). O `dusklight-ps5` relata estéreo funcionando (`ps5/CURRENT_STATUS.txt`).

### 2.10 Controle DualSense

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| Leitura | `scePadReadState`, até 4 usuários (`M/ps5/input/native_pad.cpp:10-14`) | `scePadRead` com até 64 amostras, varredura de usuários a cada 1 s (`D/ps5/src/platform.c:277`) | Dusklight | MIT |
| Exposição ao SDL | Camada Aurora própria | Driver de joystick SDL3 que se apresenta como DualSense 054c:0ce6 (`D/ps5/sdl/SDL_ps5joystick.c:118`) | Dusklight: o mapeamento de GameCube já passa por SDL | Zlib |
| Vibração | `scePadSetVibration` (`native_pad.cpp:25`) | Idem (`SDL_ps5joystick.c:137`) | Idem | |
| Sistema com o controle | Ignora amostra interceptada | Bit `0x80000000` ignorado | Idem | |

### 2.11 Arquivos, NAND e saves

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| Onde escrever | `/app0/UserData` via `portable.txt` e `Config.toml` (`M/ps5/Package-Game.ps1:41-46`) | `/app0/userdata` (`D/ps5/src/startup.c:23-24`) | `/app0/userdata` | `V/docs/PLATFORM_NOTES.md:26` diz que `/app0` é só leitura; os dois ports escrevem nele, e no 14.42 a escrita funcionou (`gpu-gate.md`) |
| `lstat`, `realpath`, `getcwd` | Substitutos; só caminho absoluto (`M/ps5/runtime/filesystem_ps5.cpp:53-99`) | `lstat` vira `stat` (`D/ps5/src/shims.c:125`); resto na plataforma, mas só se o link o pedir | Shims de `lstat` e `getcwd` em `ps5/src/shims.c` | O `getcwd` da libc derruba o título com SIGSEGV: chama `__getcwd`, que só a `libkernel_sys` exporta. Visto no 14.42 em 2026-12-28 |
| `::link` ausente | `rename` com lock de diretório (`wiicompiled-ps5-nand-publication.patch`) | Plataforma liga `link` a `ps5_link` se existir (`V/tools/radv-link.sh`, fim) | Aplicar o trecho do mkwii em `E/runtime/include/nand_settings.h` (ele aplica) | GPL-3.0 |
| FTP não escreve na pasta | | `chmod 0777` (`D/ps5/patches/dusklight.patch`, `texture_replacements.cpp`) | Fazer o mesmo para mods | |
| Espaço livre | `statvfs` retorna erro (`filesystem_ps5.cpp:99`) | `ps5_statvfs` | Plataforma | |

#### Custo de escrever, e como cada port lida com ele

Leitura de código de 2026-12-29. Os números de `P/docs/PROBE.md` são do autor da plataforma, não nossos.

- Um `write()` custa cerca de 3,3 ms, qualquer que seja o tamanho. O port do primeiro Galaxy fala em mais de 100 ms (`G1/ps5/src/main.cpp:100-103`).
- Um título grava cerca de 1,3 GiB a 242 MiB/s. Depois cai para cerca de 2 MiB/s, e só recupera parado. O limite é do processo e vale para o que chega ao armazenamento, não para a chamada usada (`P/docs/PROBE.md`, "Sustained writes").
- Ler é barato: 1,9 a 3,7 GiB/s.

| Port | Save | Log |
|---|---|---|
| mkwii-ps5 | Igual ao nosso: `fwrite` e `fflush` a cada `NANDWrite` (`ref/WiiCompiled/runtime/src/hle/storage/nand_api.cpp:297`) | Fila de 1 MiB e uma thread com um `write` a cada 500 ms; perde linhas se a fila encher (`M/ps5/runtime/async_log.cpp`) |
| FaceShip (Galaxy 2) | Grava em uma cópia `<nome>.writing`; no fechamento faz `sync_all` e `rename`. Não junta as gravações (`FB/crates/hw/src/ios/fs.rs:1-20,686`) | Um `write` por mensagem, no klog e em arquivo (`F/title/output.c`) |
| PS5_MarioGalaxy (Galaxy 1) | `write` direto por chamada (`G1/ps5/compat/src/files.cpp:355`); `rename` no lugar de link físico, que `/data` não tem (`G1/NOTES.md:156`) | Buffer de 1 MiB, descarregado a cada segundo e no fim (`G1/ps5/src/main.cpp:98-131,178`) |
| Dusklight | O jogo grava setores inteiros de 8 KiB, em uma thread própria (`ref/dusklight-ps5/src/m_Do/m_Do_MemCardRWmng.cpp`, `m_Do_MemCard.cpp:111`) | Só klog |

Nenhum deles resolve o nosso caso no save: o Brawl cria o `collect.vff`, de 14,6 MB, em gravações de 512 bytes. Para o log há dois precedentes, o do Mario Kart e o do Galaxy 1. E nenhum escreve no klog a partir da thread do jogo: o Mario Kart não usa o klog, e os outros três passam por `ps5_klog_capture_stderr`, um pipe com uma thread leitora (`P/src/klog.c`).

Medido por nós no 14.42 em 2026-12-29, 500 chamadas de cada (`ps5/src/proof.cpp`):

| Operação | Custo por chamada |
|---|---|
| Linha de 80 bytes no klog | 3450 µs |
| `write` de 80 bytes com `O_APPEND` | 746 µs |
| `fwrite` de 512 bytes com `fflush` | 838 µs |
| `fwrite` de 512 bytes sem `fflush` | 18 µs |

O nosso título fazia as três primeiras a cada `NANDWrite`, na thread do jogo: a linha de rastro no klog, a mesma linha no arquivo e o `fflush` do save. Dá cerca de 5 ms, os 223 `NANDWrite` por segundo do começo da criação do save. Eram do rastro 21.774 das 22.453 linhas do log.

O klog custa por byte, cerca de 43 µs. No menu principal, o relatório de fps escreve cerca de 4,2 KB em 15 linhas a cada 2 s; a conta prevê 182 ms, e o quadro mais longo de cada janela levou de 177 a 182 ms. Por chamada seriam só 52 ms. Juntar linhas em um registro, portanto, não economiza nada no klog.

Depois o ritmo da criação do save caiu para 17 a 18 por segundo, sem causa provada. A hipótese é o orçamento de escrita: se cada `write` pequeno gastar um bloco de 64 KiB, 18 x 2 x 64 KiB dá 2,2 MiB/s, igual ao teto.

O Mario Kart passou por algo pior: o laço de quadros ficou preso de 15 a 19 s em um `fprintf` para arquivo, durante a corrida (`M/ps5/runtime/async_log.h:4-10`).

Regra para o port: a thread do jogo não escreve no klog nem no arquivo de log, e nada descarrega um arquivo a cada gravação pequena.

### 2.12 Leitura da imagem de disco

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| Formato | Partição já extraída em pasta `DATA` | Leitor próprio de `.iso`/`.ciso` de GameCube, sem Wii (`D/ps5/nod/nod.cpp`) | **Nada**: temos leitor próprio em `E/runtime/src/disc/` | MIT |
| Achar o arquivo | Caminho fixo | Varre `/app0` e `/mnt/usb0`, `usb1` (`dusklight.patch`, `m_Do_main.cpp`) | Copiar a ideia | |

Se o título enxerga `/mnt/usb*`: o README do Dusklight diz que o título só vê a própria pasta, mas o patch tenta o USB. Não verificado.

### 2.13 Rede

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| DNS | `getaddrinfo` próprio sobre `sceNetResolver` (`M/ps5/runtime/dns_native_ps5.cpp:21-42`) | Desligada; `getnameinfo` falha (`D/ps5/src/shims.c:97`) | Um próprio, sobre `sceNetResolver`: o `ps5_getaddrinfo` da plataforma só devolve `EAI_FAIL` | GPL-3.0-only |
| Sockets | `inet_addr` trocado por `htonl` (`wiicompiled-ps5-platform-services.patch`) | | Aplicar também (o trecho aplica em `network_socket.cpp:106,118`) | |
| Netplay | Online indisponível (`M/README.md`) | | `E/runtime/src/netplay/net_socket.cpp` precisa ser testado; nenhum precedente lido usa rede em jogo | |
| Aleatório | `sceRandomGetRandomNumber`, módulo `0x00ba` (`random_ps5.cpp:21,37`) | `ps5_arc4random` | Plataforma | |

### 2.14 Relógio e pacing

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| `clock_gettime` caro | Relógio por contador, ressincroniza a cada 250 ms; mede cerca de 22 µs por leitura (`M/ps5/runtime/fast_clock_ps5.cpp:24-46`, `fast_clock.h`) | Usa o do kernel (`D/ps5/src/platform.c:73`) | Versão do WindWaker, por `rdtsc` (`WW/ps5/src/shims.c:147-220`); mede cerca de 1 µs | MIT |
| Pacing | Histórico de present próprio (`aurora_timing_ps5.cpp`) | FIFO do swapchain | Nosso pacing (`docs/frame-pacing.md`) sobre SDL_GPU | |

A diferença entre 22 µs e 1 µs não tem explicação nas fontes. Medir no nosso console.

### 2.15 Suspender e retomar

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| Menu do sistema ou modo repouso | Nenhum tratamento encontrado (`sceAgcSuspendPoint` é outra coisa: marca de submissão da GPU) | Nenhum tratamento encontrado | Testar; risco sem precedente | |

### 2.16 Interação com o kstuff

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| kstuff ativo deixa lento | Pausar; `kstuff_delay=PPSA99611:5` (`M/README.md:66-71`); cerca de 40 fps sem pausa (`M/ps5/release/README-test-final.md`, passo 4) | Não menciona; pede etaHEN ou equivalente (`D/README.md:88`) | Configurar a pausa e medir com e sem | Testado no mkwii com kstuff v1.6.7 (`M/README.md:41`) |

### 2.17 Logs

| Problema | mkwii-ps5 | PS5_Dusklight | Usar no nosso | Licença/obs. |
|---|---|---|---|---|
| Ver stderr | `freopen` para `console.log`/`stderr.log` (`wiicompiled-ps5-direct-log.patch`); escrita assíncrona em lote (`M/ps5/runtime/async_log.cpp:18,30`) | stderr vai ao klog por pipe e thread (`D/ps5/src/platform.c:52`; `P/include/ps5platform/klog.h`) | klog da plataforma; arquivo opcional | `dup2` recusado ao título |
| stdout | Redirecionado para arquivo | Não chega ao klog; Borealis escreve tudo em stderr (`borealis.patch`, `log.cpp`) | Mandar nosso log para stderr | |

## 3. Patches em código de terceiros

### 3.1 PS5_Dusklight

| Patch | Arquivo | O que muda | Precisamos? |
|---|---|---|---|
| `dusklight` | `J2DScreen.cpp` | Recolore o botão A | Não (jogo deles) |
| `dusklight` | `mods/loader/prepatch.cpp` | Sem `std::atomic_ref` na libc++ antiga | O nosso Aurora já protege o uso com `__cpp_lib_atomic_ref` (`E/aurora-main/lib/gfx/pipeline_cache.cpp:114`) |
| `dusklight` | `mods/updates.cpp`, `ui/prelaunch.cpp` | Sem HTTP, não verifica atualização | Desligar nosso updater |
| `dusklight` | `texture_replacements.cpp` | Glifos do DualSense; `chmod` para FTP | `chmod` sim |
| `dusklight` | `m_Do_main.cpp` | Acha a imagem de disco; liga dumps por arquivo | Ideia |
| `aurora` | `lib/dawn/BackendBinding.cpp` | Superfície falsa para o Dawn | Não (usamos SDL_GPU) |
| `aurora` | `lib/gfx/dds_io.cpp` | Aceita DDS sRGB | Só se usarmos texture packs |
| `borealis` | `src/crash.cpp` | Define `ElfW` | Regra geral para FreeBSD |
| `borealis` | `src/log.cpp` | Tudo em stderr | Sim, equivalente |
| `dawn` | `SystemUtils.cpp`, `platform.h` | Plataforma PS5 | Não (sem Dawn) |
| `dawn` | `native/CMakeLists.txt` | Sem DMA-BUF | Não |
| `dawn` | `Surface.cpp`, `SwapChainVk.cpp` | `VK_KHR_display` | Referência para o driver SDL |
| `dawn` | `BackendVk.cpp`, `VulkanFunctions.{cpp,h}`, `VulkanExtensions.{cpp,h}` | Sem loader Vulkan; extensão display | No SDL, o driver de vídeo resolve |
| `dawn-abseil` | `raw_logging.cc` | Título não faz `syscall` | Sim, se algo usar Abseil |
| `sdl` | `CMakeLists.txt`, `SDL_build_config.h.cmake` | Registra drivers PS5 | Sim, integrado a `AuroraSDL3Patches.cmake`, com `SDL_GPU` e Vulkan ligados |
| `sdl` | `SDL_audio.c`, `SDL_sysaudio.h`, `SDL_joystick.c`, `SDL_sysjoystick.h`, `SDL_video.c`, `SDL_sysvideo.h` | Bootstraps | Sim |
| `sdl` | `filesystem/unix/SDL_sysfilesystem.c` | Base path `/app0/` | Sim |

Outros ajustes no CMake: `ZSTD_TRACE=0` para evitar símbolo fraco indefinido (`D/ps5/cmake/ps5-game.cmake:101`).

### 3.2 mkwii-ps5

`M/patches/ps5link-sdk.patch` está vazio. `M/patches/SharpProspero.patch` repete os patches abaixo. Não usamos o SharpProspero.

| Patch do linker C# | Muda | Lição para nós |
|---|---|---|
| `sharpprospero-clock-override` | `clock_gettime` fraco | Permitir relógio próprio |
| `sharpprospero-pthread-overrides` | Atributos de mutex fracos | ABI de atributo pode divergir |
| `sharpprospero-filesystem-overrides` | `lstat`, `realpath` fracos | Mesmas funções quebradas |
| `sharpprospero-posix-error-strings` | `strerror` fraco | |
| `sharpprospero-comdat-frames` | Remove FDEs de código descartado, corrige TLS descartado | Exceções C++ dependem do `.eh_frame`; o lld deve resolver (não verificado) |

`M/patches/Wiicompiled.patch` (5124 linhas) é o instantâneo completo; `M/ps5/patches/wiicompiled-*` é a série histórica, que se sobrepõe a ele (`M/docs/BUILDING.md`: não aplicar os dois).

| Arquivo | O que muda | Precisamos? |
|---|---|---|
| `aurora-main/...gx/*`, `lib/gx/*`, `lib/gfx/*`, `webgpu/gpu.hpp`, `aurora.h`, `cmake`, `tests` | Separa o frontend GX e adiciona `BACKEND_AGC` | Não. Backend AGC |
| `dependency-additions/.../register_*`, `frontend.*`, `byte_buffer.hpp`, `hash.hpp` etc. | Decodificador de registradores para AGC | Não |
| `dependency-additions/.../ppc_memory_helpers.cpp` | `dcbz` resolve leituras adiadas | Conferir `memset_zero_32` (`E/runtime/src/ppc_helpers.cpp:831`) só se houver leitura adiada |
| `aurora-main/lib/dolphin/card.cpp`, `nand_path.h`, `ax_mix.cpp`, `recomp_mod_loader.cpp` | Sem `current_path`; usa `/app0` | Sim |
| `host_platform.cpp`, `runtime_config.h` | Caminhos do PS5 e API gráfica `agc` | Caminhos sim; API gráfica: só Vulkan |
| `main.cpp` | Sem handler POSIX; log direto em arquivo | Parcial |
| `system_bridge.cpp` | Sem `setjmp` nos construtores | Só se o handler não funcionar |
| `guest_flat_memory.h`, `memory.h`, `memory.cpp`, `memory_access.h`, `ppc_isa_quantized.h` | Acesso checado, leituras adiadas, página de 16 KiB | Não. Nosso padrão é lean |
| `host_context.{h,cpp}` | Include de `<cstddef>` | Não |
| `audio_backend.{h,cpp}` | Contagem do subsistema SDL | Não |
| `audio.cpp` | `std::min<int64_t>` | Se não compilar |
| `gx_dl.cpp` | Memória de GPU para arrays; registra exceção engolida | Só o log, como ideia |
| `gx_fifo.cpp`, `gx_stubs.cpp`, `abi_bridge.h`, `hle_stubs.h`, `abi_bridge.cpp` | Instrumentação de profiler | Não |
| `os_scheduler.cpp` | Contadores de ociosidade | Não |
| `nand_settings.h` | Publicação sem `link` | Sim |
| `network_internal.h`, `network_socket.cpp` | `netinet/in.h`; sem `inet_addr` | Sim |
| `settings_overlay.cpp` | Overlay opcional sem ImGui | Não (teremos ImGui via SDL_GPU) |
| `music_attenuation.cpp` | Não verificado | Não verificado |
| `cryptopp/cpu.cpp`, `hrtimer.cpp` | Sem `sys/auxv.h`; relógio de thread | Sim; os dois arquivos são idênticos à base |

## 4. O patch do runtime do mkwii se aplica à nossa árvore?

Como um todo, não. Medido com `patch -p1 --dry-run` em `E/`, mais `diff` contra a base `209405d`. O clone em `ref/WiiCompiled` está em `d429239`, 277 commits à frente; a comparação usa a base, não o HEAD. "Linhas" é o total de linhas `<` e `>` do `diff`. Todos os arquivos existem na nossa árvore, salvo indicação. A existência de cada **função** só foi conferida onde a última coluna a nomeia.

| Arquivo (`runtime/`) | Nossas / base | Linhas | Hunks ok / falha | Função alvo na nossa árvore |
|---|---|---:|---|---|
| `include/abi_bridge.h` | 941 / 794 | 315 | 5 / 0 | Aplica; só profiler |
| `include/audio_backend.h` | 133 / 48 | 85 | 1 / 0 | |
| `include/guest_flat_memory.h` | 143 / 126 | 43 | 1 / 1 | `RequiresCheckedAccess` existe (`:86-135`); base flat mudou |
| `include/hle_stubs.h` | 100 / 47 | 59 | 1 / 0 | `PPC_NATIVE_OVERRIDE` existe (`:94`) |
| `include/host_context.h` | 27 / 24 | 13 | 2 / 0 | `Create` existe (`:18`) |
| `include/isa/ppc_isa_quantized.h` | 2036 / 1839 | 415 | 0 / 2 | Não conferido |
| `include/memory.h` | 121 / 116 | 19 | 1 / 1 | Não conferido |
| `include/memory_access.h` | 1210 / 732 | 638 | 2 / 8 | Reescrito (modo lean) |
| `include/nand_path.h` | 242 / 195 | 49 | 1 / 0 | `BootstrapPayloadPath` existe (`:91`) |
| `include/nand_settings.h` | 233 / 220 | 15 | 3 / 0 | `Ensure` existe (`:150`), ainda com `::link` (`:206`) |
| `include/runtime_config.h` | 1468 / 1044 | 640 | 1 / 2 | `IsSupportedGraphicsApi` existe (`:187`) |
| `src/abi_bridge.cpp` | 857 / 486 | 401 | 2 / 0 | |
| `src/audio_backend.cpp` | 752 / 203 | 589 | 1 / 1 | `EnsureInitializedLocked` existe (`:256`) |
| `src/hle/audio/audio.cpp` | 845 / 541 | 446 | 0 / 1 | `ConsumeAudioPollDeltaMicros` existe (`:573`) |
| `src/hle/audio/ax_mix.cpp` | 1620 / 1571 | 81 | 1 / 0 | `FindDspCoefficientRom` existe (`:37`) |
| `src/hle/gx/gx_dl.cpp` | 2558 / 1521 | 1217 | 3 / 2 | `ApplyAuroraArraysForDisplayList` existe (`:1383`) |
| `src/hle/gx/gx_fifo.cpp` | 1624 / 791 | 851 | 0 / 1 | Não conferido |
| `src/hle/gx/gx_stubs.cpp` | 215 / 130 | 163 | 0 / 1 | Não conferido |
| `src/hle/net/network_internal.h` | 269 / 269 | 2 | não contado | |
| `src/hle/net/network_socket.cpp` | 533 / 530 | 7 | 2 / 0 | `ResolveDefaultInterfaceIp` existe (`:104`) |
| `src/hle/os/os_scheduler.cpp` | 612 / 563 | 151 | 3 / 2 | `VI_HLE_WaitForNextRetracePoll` (`:287`) |
| `src/host_context.cpp` | 459 / 270 | 205 | não contado | Muito diferente (assembly AArch64, arena Android) |
| `src/main.cpp` | 1998 / 1515 | 1107 | 2 / 1 | `InstallPosixMemoryFaultHandler` (`:1384`), `InitializeProcessTranscript` (`:676`) |
| `src/memory.cpp` | 1317 / 795 | 1046 | 11 / 8 | Reescrito |
| `src/music_attenuation.cpp` | 587 / 564 | 61 | 0 / 3 | Não conferido |
| `src/platform/host_platform.cpp` | 148 / 85 | 69 | 1 / 1 | `ExecutableDirectory` (`:70`), `ApplicationDataDirectory` (`:103`) |
| `src/ppc_helpers.cpp` | 905 / 932 | 159 | 0 / 1 | `memset_zero_32` existe (`:831`) |
| `src/recomp_mod_loader.cpp` | 427 / 442 | 97 | 1 / 0 | `RegisterDvdOverlayRoot` (`:264`) |
| `src/settings_overlay.cpp` | 2703 / 1436 | 1517 | 0 / 3 | Não conferido |
| `src/system_bridge.cpp` | 574 / 647 | 171 | 0 / 4 | Não conferido |
| `third_party/cryptopp/{cpu,hrtimer}.cpp` | iguais | 0 | não contado | Aplicável à mão |

No Aurora, a nossa árvore troca WebGPU por SDL_GPU: `lib/webgpu/gpu.hpp` não existe. Falham hunks em `GXDispList`, `GXGeometry`, `GXTransform`, `gfx/common`, `gfx/texture*`, `command_processor` e `gx.hpp`. Nada disso interessa sem AGC.

Conclusão: aproveitar à mão `nand_settings.h`, `nand_path.h`, `ax_mix.cpp`, `recomp_mod_loader.cpp`, `host_platform.cpp`, `network_socket.cpp` e `cryptopp`. O resto é AGC, profiler ou memória flat.

O lugar certo para nos basear é o alvo Switch (`MKW_PLATFORM_SWITCH`, `E/runtime/src/platform/horizon.c`, patches `__SWITCH__` no Aurora).

## 5. Licenças

| Grupo a copiar | Licença (onde está escrita) | Compatível com GPLv3 |
|---|---|---|
| `D/ps5/src/platform.{c,h}` | MIT, texto no cabeçalho e `D/LICENSING.md` | Sim |
| `D/ps5/src/{startup,shims}.c`, `tools/*.sh`, `cmake/`, `nod/nod.cpp` | `SPDX: MIT` | Sim |
| `D/ps5/sdl/`, `patches/sdl.patch`, `WW/ps5/sdl/` | `SPDX: Zlib` | Sim |
| `D/ps5/tools/png-to-title-dds.py` | `GPL-3.0-or-later` | Sim |
| `D/ps5/patches/{dawn,aurora,borealis,dawn-abseil,dusklight}` | BSD-3, MIT, MIT, Apache-2.0, CC0 (`D/LICENSING.md`) | Sim |
| `WW/ps5/src/` | `SPDX: MIT` (`platform.c`: MIT no cabeçalho, `WW/LICENSING.md`) | Sim |
| `WW/ps5/patches/wwhd.patch` | MPL-2.0 (`WW/LICENSING.md`) | Sim, salvo arquivo marcado como incompatível (não verificado) |
| `V/tools/radv-link.sh`, `tooling/native/*`, `vendor/ps5/sdk/stubs/*` | `GPL-3.0-or-later` | Sim |
| `PS5_PayloadSDK` (fork) e `platform/` | GPL-3.0 (`LICENSE`); arquivos com `GPL-3.0-or-later` | Sim |
| `P/src/regex/`, `P/src/dlmalloc/` | MIT | Sim |
| `M/ps5/runtime/*` com SPDX, `M/ps5/sdl/*` | `GPL-3.0-only` | Sim, mas o conjunto deixa de poder ser "ou posterior" |
| `M/ps5/runtime/context_x86_64.{h,S}`, `guest_memory_ps5.{cpp,h}`, `host_context_ps5.cpp`, `cxx_platform_ps5.cpp`, `title_lifecycle.h` | **Sem SPDX**; vale só o `M/LICENSE` (texto GPLv3) | Sim, tratar como GPL-3.0-only |
| ps5link-sdk (shader `.sb` usado pelo mkwii) | Não verificado (repositório não está em `ref/`) | Não copiar |
| `dusklight-ps5/ps5/` | `SPDX: MIT` | Sim |

A nossa árvore tem `LICENSE` GPLv3 e 6 arquivos com SPDX `GPL-2.0-or-later` (por exemplo `runtime/src/disc/wia_reader.cpp`); a combinação é GPLv3.

Código ou binário da Sony:

- **mkwii** exige um `libc.prx` assinado, copiado de um jogo do console (`M/docs/LIBC_EXTRACTION.md:5-15`). É da Sony e não pode ser distribuído. **Não usar.**
- **Alternativa**: o PS5_Vulkan gera o próprio `libc.prx` a partir de fonte GPL-3.0-or-later (`V/runtime/README.md:4-22`), SHA-256 `e6ff45d1...036`. A lista de símbolos foi registrada observando o módulo do console (`:16`); o README diz que não há código copiado. Testado pelo autor em 6.02 e 12.70 (`V/docs/PLATFORM_NOTES.md:16-17`), e por nós no 14.42 (`gpu-gate.md`).
- **O nosso binário** contém código do jogo recompilado. Não distribuir (mesmo aviso em `WW/LICENSING.md`).
- **Ícones e marcas**: não copiar as artes dos ports; o `icon0.png` do mkwii vem do exemplo do SharpProspero.

## 6. Armadilhas registradas

| Armadilha | Fonte |
|---|---|
| Pilha padrão de thread é 64 KiB; um quadro de 66 KB derrubou o título | `P/docs/PROBE.md:273-280` |
| Heap privado da libc acaba cedo; usar heap em memória direta | `P/include/ps5platform/heap.h:6` |
| Memória flexível: 448 MiB; direta: 12 GiB; nada acima de 1 TiB | `P/docs/PROBE.md:22-24,105-106` |
| Memória direta liberada volta com o conteúdo antigo | `P/docs/PROBE.md:115` |
| `sysconf` diz 16 CPUs; o título roda em 13 (0 a 12) | `P/docs/PROBE.md`, depois da linha 280 |
| Escrita sustentada cai de 242 para 2 MiB/s após cerca de 1,3 GiB; `fwrite` é o caminho lento | `P/docs/PROBE.md:177-199` |
| Executar em memória mapeada: mapear RW e depois `sceKernelMprotect`; `shared-memory JIT` recusado | `P/docs/PROBE.md:32` e seção do JIT |
| `localeconv` vazio: parser de JSON leu 0.62 como 0 | `D/ps5/tools/link-title.sh:66-100` |
| `opendir`, `statvfs`, `realpath`, `syscall`, `openat` etc. faltam, falham ou travam | `P/include/ps5platform/libc.h` (comentário inicial) |
| `lstat` falha para o título; Aurora não criava o save | `D/ps5/src/shims.c`, comentário de `ps5dl_lstat` |
| Construtores em ordem inversa | `D/ps5/tools/cc-init-array.sh` |
| RADV compilado com clang antigo não liga; exige LLVM 22 ou mais novo (o 23 funcionou, `gpu-gate.md`) | `D/README.md:144` |
| `eboot.bin` e `libc.prx` sem permissão de execução: CE-107750-0; `SITE CHMOD` pode mentir | `M/ps5/release/README-test-final.md:92-94` |
| ShadowMountPlus 1.7 alpha recusou o `title information`; usado 1.6beta16 | `M/README.md`, "Requirements" |
| ShadowMountPlus aumenta sozinho o `kstuff_delay` quando acha que o jogo travou | `M/ps5/release/README-test-final.md`, passo 4 |
| Falta de `portable.txt` deixou tela preta na release | `M/README.md`, "Download" |
| Pasta e imagem com o mesmo title ID: o ShadowMountPlus pode preferir a antiga | `V/docs/TROUBLESHOOTING.md`, "Do not leave both" |
| Título só sobe com o anterior totalmente fechado | `V/docs/TROUBLESHOOTING.md` |
| `FTP` não escreve em pasta criada pelo título sem `chmod` | `D/README.md`, "Texture packs" |
| `clock_gettime` caro em caminho quente | `M/ps5/runtime/async_log.cpp:18`; `WW/ps5/src/shims.c:147` |
| Firmwares testados: Dusklight um console sem versão informada; dusklight-ps5 9.00; WindWaker 13.60 | `WW/README.md:23`; `dusklight-ps5/ps5/CURRENT_STATUS.txt:8` |

## 7. Não verificado

- O comportamento destes ports no FW 14.42. O `libc.prx` gerado e o RADV foram testados e funcionam (`gpu-gate.md`).
- SDL_GPU sobre o RADV do PS5 (extensões, features, swapchain em `VK_KHR_display`).
- Se o toolchain do `ps5-payload-dev/sdk` original, sem o fork, serve: os ports com RADV usam o fork.
- Views da janela lean com página de 16 KiB; `shm_open` com nome em um título.
- libco x86-64 no console.
- Quantas threads do guest o Brawl cria e o tamanho total das regiões do guest.
- Suspender, modo repouso e botão PS durante o jogo.
- Sockets UDP em jogo (netplay e rollback).
- Acesso a `/mnt/usb*` por um título. `/app0` é gravável no 14.42 (`gpu-gate.md`).
- Licença do ps5link-sdk; patches do PS5_Mesa (fora do escopo).
- O original do Dusklight não foi clonado: a comparação com ele é o próprio conteúdo dos patches.
- Desempenho: os fps citados são relatos dos autores.
