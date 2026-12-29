# Alvo Switch ("Horizon") vs. desktop: mapa para o port PS5

Leitura estática em 2026-12-28. Nada foi compilado nem executado.
Caminhos sem prefixo são relativos a `wiicompiled/runtime/`; `aurora/` é `wiicompiled/aurora-main/`.
Coluna PS5: **Switch** (igual ao Switch), **POSIX** (igual ao desktop/POSIX), **própria** (implementação própria), **n/a**.

## 1. Resumo

### Seleção e build

- Toolchain: `cmake/Horizon.cmake`. Uso documentado: `cmake ... -DNATIVE_ARGS=-DCMAKE_TOOLCHAIN_FILE=.../Horizon.cmake -P build.cmake` (`cmake/Horizon.cmake:3`).
- Exige devkitPro (`$DEVKITPRO`, padrão `/opt/devkitpro`): devkitA64 (newlib, libstdc++) e libnx (`:4-11`). Compila com Clang e linka com o `g++` do devkitA64 (`:34-37`).
- Define `CMAKE_SYSTEM_NAME Generic`, processador `aarch64`, `NINTENDO_SWITCH TRUE`, `-D__SWITCH__`, `-march=armv8-a+crc+crypto -mtune=cortex-a57` (`:13-30`).
- `CMakeLists.txt:42-44`: `NINTENDO_SWITCH` + ARM64 define `MKW_PLATFORM_SWITCH`.
- Saída: ELF, depois `horizon_nop_chkfeat.py`, `nacptool` (`.nacp`) e `elf2nro` (`.nro`) (`cmake/PublicProducts.cmake:376-382`). Sem RomFS nem ícone nesse comando. Os dados ficam em `sdmc:/WiiCompiled` (`src/platform/host_platform.cpp:71-75`).
- Opção obrigatória: `MKW_HORIZON_VULKAN_LIBRARY`, o `libvulkan.a` estático do Mesa NVK (`cmake/PublicProducts.cmake:356-360`).

### O que falta no repositório

- O Mesa NVK para Horizon não está no repositório nem há script ou referência para obtê-lo. Sem ele o configure para (`:357-358`).
- `zstd`, `z` e `expat` vêm das portlibs do devkitPro (`:360`; `CMakeLists.txt:507-508`), também externas.
- Não há workflow nem script que faça o build Switch: a busca por `Horizon.cmake`, `.nro`, `devkitPro` e `libnx` em `.github`, `tools`, `build.cmake` e `server` não achou nada além de um comentário no tradutor e de `THIRD-PARTY-NOTICES.md`. `docs/jit-design.md:36-37` só registra que o Horizon usa o interpretador.
- Os arquivos que o CMake cita para o Switch dentro do repositório existem: `horizon.c`, `horizon_nop_chkfeat.py`, `mbedtls-horizon.h`, `abseil-horizon.patch`, `SDL_horizonvulkan.c`.
- Há comentários citando scripts externos que não estão no repositório (`hw-vanilla.sh`, `hzs_hw_tel.sh`: `src/platform/horizon.c:990,996`).

### `game_switch/` não é o console

`game_switch/game_switch.cpp:1` é a **troca de jogo** em execução (vanilla para mod e vice-versa, com snapshot do estado). Só compila com `BRAWL_ONLINE_ROOT` (`cmake/PublicProducts.cmake:87,109`). `include/game_switch_state.h` e `DetClock::SetNowForSwitch` (`include/det_clock.h:59-61`) são da mesma função. Nada disso é do Nintendo Switch. Para o PS5: partes são `_WIN32`/`__linux__`/`__APPLE__` (`game_switch.cpp:106,216`), então os snapshots dessa troca ficam desligados sem ajuste.

### O `horizon.c` atual força vanilla

`src/platform/horizon.c:990-994`: um construtor define sempre `HZS_VANILLA=1` ("vanilla-only NRO; P+'s codes ... crash it"). Isso desliga códigos Gecko e SD virtual (`include/runtime_config.h:1328`). O alvo Switch, como está no repositório, **não roda mods**. O atalho ZR (`horizon.c:125-148`) fica redundante.

### Atenção para o PS5: `__linux__` não existe

O Clang com `-target x86_64-sie-ps5` (o usado por `prospero-clang`) define `__FreeBSD__`, `__PROSPERO__`, `__unix__` e `__x86_64__`, mas **não** `__linux__` (verificado com `clang -dM -E`). O toolchain `prospero.cmake` do SDK usa `CMAKE_SYSTEM_NAME FreeBSD`. Portanto "POSIX" na tabela quase sempre pede editar uma guarda.

## 2. Pontos de diferença

### 2.1 CMake

| arquivo:linha | Desktop | Switch | PS5 | Nota |
|---|---|---|---|---|
| `CMakeLists.txt:33-55` | escolhe Windows, macOS, Linux ou Android | `MKW_PLATFORM_SWITCH` | própria | FreeBSD cai no `FATAL_ERROR` (:51). |
| `CMakeLists.txt:61-81` | `-march` x86 conforme `MKW_HOST_ISA` (padrão v3) | flags ARM do toolchain | POSIX | Zen 2 atende v3. Conferir `-mno-vzeroupper` no SDK. |
| `CMakeLists.txt:83-101` | flat OFF, lean ON por padrão | flat forçado OFF | Switch | Usar lean. |
| `CMakeLists.txt:107-131,480-482` | JIT ON em x86-64 Linux/Windows | OFF, `src/jit` removido | Switch | Já fica OFF em FreeBSD. |
| `CMakeLists.txt:227-232` | libco em Linux x86-64 e macOS x86-64 | não usa | própria | Incluir PS5 na condição. |
| `CMakeLists.txt:286-311` | mbedTLS baixado (menos Windows) | `mbedtls-horizon.h` + `__unix__=1` | própria | `__unix__` já definido no PS5. Entropia: ver 2.2. |
| `CMakeLists.txt:374-390` | opções `DAWN_*` por sistema | cai no `else` | n/a | Aurora usa SDL_GPU. Não achei Dawn no build do Aurora. |
| `CMakeLists.txt:487-490` | sem assembly | `aarch64/co_switch.S` | n/a | PS5 não deve pegar (só `MKW_TARGET_ARM64`). |
| `CMakeLists.txt:505-518` | zstd do Aurora ou vendorizado | `zstd` do sistema | POSIX | O `else` vendorizado serve. |
| `CMakeLists.txt:976-981,1035` | testes | teste ABI AArch64 | n/a | `if(UNIX)` pode ligar testes no PS5; `huge_text` só Linux (:1035). |
| `cmake/PublicProducts.cmake:159-167,341-353` | libs por sistema (`dl`, `android`) | nenhuma | própria | Ramo PS5 com libco e RADV. |
| `cmake/PublicProducts.cmake:218-231,294-296` | `mkw_cpu_baseline` em x86-64 | não compila | POSIX | Checagem de CPU; inofensiva. |
| `cmake/PublicProducts.cmake:261-267` | objdump do host | objdump aarch64 | POSIX | |
| `cmake/PublicProducts.cmake:354-361` | SDL/loader Vulkan do sistema | NVK estático + `zstd z expat` | própria | Receita RADV, seção 3. |
| `cmake/PublicProducts.cmake:362-375` | nada | `-u vk_icdGetInstanceProcAddr`, 18 `--wrap`, adiciona `horizon.c` (C, sem PCH) | própria | RADV também usa `--wrap` (`pthread_create`, `malloc`...): não duplicar. |
| `cmake/PublicProducts.cmake:376-382` | copia recursos ao lado do exe | `.nacp` + `.nro` | própria | Empacotamento do título/ELF. |
| `cmake/PublicProducts.cmake:428-435` | copia `cacert.pem` (menos Windows) | idem | Switch | |
| `cmake/Layout.cmake:36-38` | PGO instrumentado | proibido | Switch | Coletar no PC. |
| `cmake/Layout.cmake:53-58` | `-ffunction-sections` (Linux/Android) | idem | própria | A condição não inclui PS5. |
| `aurora/extern/CMakeLists.txt:86-90` | abseil sem patch | `abseil-horizon.patch` | própria (não verificado) | O patch trata sysinfo, thread_identity, elf_mem_image e fuso. Talvez FreeBSD compile sem ele. |
| `aurora/cmake/AuroraSDL3Patches.cmake:137-163` | SDL detecta o sistema | ramo `NINTENDO_SWITCH` | própria | Seção 3. |

### 2.2 Código

| arquivo:linha | Desktop | Switch | PS5 | Nota |
|---|---|---|---|---|
| `src/platform/horizon.c` | não existe | cola de plataforma (cerca de 1200 linhas) | própria | Seção 4. |
| `src/platform/host_platform.cpp:71-101` | diretório do executável | `sdmc:/WiiCompiled` | própria | Sem ramo, FreeBSD retorna `nullopt` (:65-66). Usar `/data/...`. |
| `src/platform/host_platform.cpp:103-139` | XDG / HOME | mesmo ramo (cai no cwd sem HOME) | própria | |
| `src/host_context.cpp:11-38` | libco (x86-64) | assembly AArch64 | própria | PS5 cai no `#error` (:37). Incluir `__PROSPERO__` no ramo libco (:28, :300). |
| `src/host_context.cpp:201-213,268-269` | `mmap` + guard page | pilhas no heap | POSIX (não verificado) | Só no backend AArch64; o ramo libco usa `mmap` (:394). |
| `src/lean_window.cpp:121-132` | `mmap`/`mprotect`, views compartilhadas | `svcMapMemory`, sem views nem proteção | própria | POSIX (:134-187) usa `shm_open` sem `__linux__`; memória direta no PS5 é outra. |
| `src/memory.cpp:755-757,820-828` | memória nova já zerada; falha de mirror é erro | zera à mão; mirrors separados | própria | Depende do item acima. PS5 deve ter mirrors (não verificado). |
| `src/memory.cpp:1019-1037` | alias + store view (Linux/Windows) | `alias = false` | Switch | Condição é `__linux__`; PS5 já fica sem alias. |
| `src/memory.cpp:57-93,193` | nada | dump de páginas em fallback | n/a | Telemetria. |
| `src/main.cpp:51-53,1346,1544-1546` | handler de falha POSIX | sem sinais | própria (não verificado) | `host_fault_context.h` não tem ramo FreeBSD: `Platform::Unknown`, sem recuperação. |
| `src/main.cpp:59-66,411-419,1553-1555` | nada | `HZ_TRACE` no canal do kernel | própria | Equivalente: klog. |
| `src/main.cpp:1511-1539` | `--probe-disc`, `--save-dir` | removidos | Switch | Sem launcher. |
| `src/main.cpp:1547-1565` | huge text (Linux) | nada | n/a | Só `__linux__`. |
| `src/main.cpp:1582-1586` | rejeita argumentos | aceita o argv do loader | Switch | O elfldr pode passar argv (não verificado). |
| `src/main.cpp:1713-1723` | tamanho de janela da config | tamanho do display | própria | |
| `src/main.cpp:1792-1796` | Wii Remote conforme config | desligado | Switch | |
| `src/main.cpp:1797-1804` | SDL escolhe drivers | vídeo e áudio `dummy`, log GPU verboso | própria | Com drivers SDL PS5 reais, não forçar dummy. |
| `src/audio_backend.cpp:181-,306-313,346-350,354-396,408-427`; `include/audio_backend.h:126` | stream SDL no dispositivo | stream sem dispositivo, thread `audout` | própria | Preferir driver SDL de áudio PS5; então vale o ramo desktop. |
| `src/hle/input/pad.cpp:293-298,672-673` | `_Exit` / `MKW_EXIT_AFTER_SECONDS` | `HorizonExitNow` | POSIX (conferir saída limpa) | Só testes. |
| `src/hle/storage/nand_fs.cpp:120-182` | `rename` atômico | troca em 3 passos com `.old` | POSIX | UFS tem rename atômico (não verificado em `/data`). |
| `src/hle/vi.cpp:55-57,1312-1318` | `getrusage` | omitido | POSIX (não verificado) | |
| `src/hle/net/network_ssl.cpp:20-28` | relógio do mbedTLS | tick do libnx | POSIX (não verificado) | |
| `include/wii_es_crypto.h:26,158-170` | `AutoSeededRandomPool` | `RandomPool` semeado por `randomGet` | não verificado | Depende de haver `/dev/urandom` ou `getrandom` no título. |
| `src/netplay/net_socket.cpp:33-35,913-919` | `getifaddrs` | `gethostid`, sem broadcast | própria | Sockets via SceNet; descoberta LAN depende do broadcast. |
| `include/platform/local_control_socket.h:9,56-57` | socket Unix ou TCP | só TCP | Switch | |
| `src/updates.cpp:107-109` | checa releases | retorna vazio | Switch | |
| `src/discord_presence.cpp:26,333-336` | IPC do Discord | desligado | Switch | |
| `src/abi_bridge.cpp:19-22,817,826`; `include/hz_perf.h:12-17,43-52` | contadores desligados | `MKW_HZ_PERF=1`, `cntpct_el0` | n/a | Há ramo `__builtin_readcyclecounter` se quiser medir. |
| `aurora/lib/gx/command_processor.cpp:46-59,3347` | macros vazias | contadores no draw | n/a | |
| `aurora/lib/gfx/pipeline_cache.cpp:350-354` | formato comum | reescreve sem rename | Switch | Vale para todas as plataformas. |

Arquivos da lista sem guarda própria do console, só comentários ou a troca de jogo: `include/fiber_manager.h`, `include/save_states.h`, `include/brawl_online_bridge.h`, `brawl_online/brawl_online_harness.cpp`, `include/det_clock.h`, `include/game_switch_state.h`, `game_switch/game_switch.cpp`.

### 2.3 Pontos sem guarda Switch que o PS5 também precisa olhar (`__linux__`)

`src/netplay/font_file_map.cpp:22,52`; `src/netplay/netplay_start.cpp:29`; `src/hle/storage/nand_api.cpp:11,69`; `src/music_attenuation.cpp:21,207,477` (desligar); `aurora/lib/window.cpp:562,845`; `aurora/lib/gx/gx_worker.cpp:23,419`; `brawl_online/brawl_online_harness.cpp:42,945,1058`; `include/host_fault_context.h:30,116-119`; `src/guest_flat_memory.cpp:506` (só build flat). O efeito de cada um não foi analisado (ver `inventario.md`).

Código AArch64 que o PS5 não deve pegar (guardado por `__aarch64__`, então x86-64 já evita): `src/platform/aarch64/co_switch.S`, ramos ARM em `host_context.cpp`, `mtx.cpp`, `g3d_native.cpp`, `game_natives.cpp`, `axfx_native.cpp`, `det_clock.cpp:89`. Os cabeçalhos `include/isa/` são a semântica PPC comum a todos os alvos, não são específicos de AArch64 pelo nome.

## 3. Renderizador

### Como o `SDL_horizonvulkan.c` se encaixa

1. `AuroraSDL3Provider.cmake:144-158` aplica `AuroraSDL3Patches.cmake` por `PATCH_COMMAND` (ou direto em árvore já existente). Os patches são substituição exata de texto e falham se a versão do SDL mudar.
2. No `CMakeLists.txt` do SDL entra o ramo `NINTENDO_SWITCH` (`AuroraSDL3Patches.cmake:139-163`).
3. O arquivo é copiado para `src/video/dummy/` (`:182-183`) e `SDL_nullvideo.c` passa a chamar `HORIZON_SetupVulkan(device)` (`:184-193`).
4. Não é um driver SDL novo. Ele preenche 5 ponteiros `Vulkan_*` do `SDL_VideoDevice` do driver **dummy** (`cmake/sdl-horizon/SDL_horizonvulkan.c:87-94`):
   - `LoadLibrary`: usa o `vkGetInstanceProcAddr` linkado, sem loader (`:21-33`).
   - Extensões: `VK_KHR_surface` + `VK_NN_vi_surface` (`:40-48`).
   - Superfície: `vkCreateViSurfaceNN` sobre `nwindowGetDefault()` (`:50-69`).
5. Display dummy passa a ter o tamanho real (`:78-85`; patch `:195-209`).
6. A swapchain é a normal do SDL_GPU (`SDL_ClaimWindowForGPUDevice`, `aurora/lib/gpu/gpu.cpp:1683,1706`).

Outros patches Switch: `SDL_DYNAMIC_API 0` (`:164-171`), sem `tm_gmtoff` (`:173-180`), aceitar driver sem conformidade (`:210-224`), diretório atual POSIX (`:226-245`), sem prioridade de thread (`:247-256`).

### Subsistemas SDL no Switch

- Ligados: threads pthread, timers, time, fsops POSIX, Vulkan e, por ele, SDL_GPU Vulkan (`:143-160`).
- Resto em dummy (`:137-138`): vídeo e áudio são escolhidos por hint (`src/main.cpp:1800-1801`). Controle é um gamepad virtual alimentado por libnx (`src/platform/horizon.c:537-581`).

### Shaders e cache

- Os shaders GX são GLSL gerado em execução e compilado para SPIR-V pelo glslang (`aurora/extern/CMakeLists.txt:250-266`; `aurora/lib/gpu/gpu.cpp:2118-2127`). Vale igual no PS5.
- Lista de configurações de pipeline: `pipeline_cache.bin` (`aurora/lib/gfx/pipeline_cache.cpp:357`).
- `VkPipelineCache` em `vulkan_pipeline_cache.bin`, ligado ao SDL_GPU por patch (`AuroraSDL3Patches.cmake:2628-2742`; `gpu.cpp:1999,2143-2147`). Também comum a todas as plataformas Vulkan.
- Específico do Switch: cache em disco do Mesa (`sdmc:/.mesa`), deixado ligado porque o NVK o chaveia pelo build id (`horizon.c:100-103`). O comentário acima dessa linha ainda diz "Off", está desatualizado.

### O que o PS5 precisa fornecer (RADV estático, `VK_KHR_display`)

| Item | Switch | PS5 |
|---|---|---|
| Entrada Vulkan | `vkGetInstanceProcAddr` | entrada do arquivo RADV (WindWakerHD usa `vk_icdGetInstanceProcAddr`) |
| Extensão de superfície | `VK_NN_vi_surface` | `VK_KHR_display` |
| Superfície | NWindow | plano/modo do primeiro display; `SDL_Vulkan_Display_CreateSurface` |
| Tamanho do display | nwindow | modo do `VK_KHR_display` (1080p no exemplo) |
| Conformidade | patch `__SWITCH__` | **o mesmo patch é necessário**: o RADV reporta `conformanceVersion` 0.0.0.0 (README do PS5_Vulkan, "The RADV port") |
| Link | `.a` + `zstd z expat` | receita de `tools/radv-link.sh`: `--whole-archive`, libc++/libc++abi/libunwind, `libclang_rt.builtins`, `libps5platform.a`, `--wrap` de pthread, stdio e alocação, muitos `--defsym=...=ps5_...`, version script e linker script próprio |

Referência pronta: `ref/WindWakerHD/ps5/sdl/SDL_ps5video.c` (driver SDL de vídeo completo) e `ref/WindWakerHD/ps5/patches/sdl.patch` (vídeo, áudio e joystick PS5). É um driver próprio, não um enxerto no dummy. Conferir licença (o `.c` declara Zlib) e a versão do SDL contra a do Aurora.

A receita RADV faz `--wrap` de `malloc` e família: todo o título passa a alocar em memória direta. Isso afeta o orçamento de memória do guest e das fibras.

## 4. Memória, fibras, threads, JIT, rede e patches

### Opções

| Opção | Switch | Origem |
|---|---|---|
| `MKW_FLAT_MEMORY` | OFF (forçado) | `CMakeLists.txt:84-87` |
| `MKW_LEAN_MEMORY` | ON (padrão) | `:93-98` |
| `MKW_JIT` | OFF (sem memória executável) | `:107-114`; `docs/jit-design.md:36-37` |
| `MKW_HZ_PERF` | ON | `include/hz_perf.h:12-17` |

### Memória

Janela de 1 GiB reservada antes de qualquer inicializador (`horizon.c:276-318`), preenchida com heap via `svcMapMemory` (`:320-331`). Perdas: aliases/mirrors compartilhados, buracos legíveis como zero (`src/memory.cpp:843`), store view e proteção (`src/lean_window.cpp:132`). Memória é toda comprometida, sem paginação sob demanda.

### Write traps

A janela lean usa uma "store policy" em software (`src/guest_code_patch.cpp:254`; `src/memory.cpp:1052-1053`), e o Switch roda sem proteção de página. As marcas de rollback são por store (`MKW_LEAN_DIRTY_MARKS`, `CMakeLists.txt:133-136`). O `:653` do `guest_code_patch.cpp` cita exceção + `mprotect` no build **flat**. Para o PS5 com lean, tratamento de falha não parece ser requisito (não verificado em execução).

### Fibras e threads

- Fibras: assembly AArch64 (`src/host_context.cpp:287-298`), pilhas no heap sem guard page.
- TLS nativo via `tpidr_el0`, com `threadCreate` interceptado (`horizon.c:19-50`). O PS5 compila com `-femulated-tls` (`prospero-clang`); o `horizon.c:243` tem um emutls próprio porque o padrão custava cerca de 10% da thread principal. Vale medir no PS5.
- Sem prioridade de thread no SDL; sem sinais.

### JIT e mods

Sem JIT: código não traduzido é interpretado. `docs/performance.md:40-59`: code variants levam de 343 mil para 13 mil instruções interpretadas por frame. No Switch, P+ está desligado à força (seção 1).

### Rede

Não há chamada a `socketInitialize` no repositório (busca em tudo menos `build/` e `docs/`). Se o libnx não inicializar sozinho, netplay e rede HLE não funcionam no Switch: não verificado. Não trate a rede do Switch como caminho testado.

### O que mais o `horizon.c` faz (cada um precisa de decisão no PS5)

| Função | Linhas | PS5 |
|---|---|---|
| stdout/stderr para canal de debug e `debug-NNNN.log` | 56-98, 150-170 | própria (klog) |
| Variáveis de ambiente por `env.txt` | 100-121 | própria (mesma ideia) |
| Gamepad virtual 60 Hz | 537-581 | n/a se houver driver SDL de joystick |
| Wraps de arquivo/thread/exit/throw para log | 362-535 | n/a (diagnóstico) |
| Sampler, profiler, call bench, telemetria | 607-, 846, 880, 901, 1000-1204 | n/a |
| `fchmod`, `fchown`, `geteuid`, `fdatasync` | 982-987 | não verificado |

Não há `appletMainLoop` no repositório: não achei tratamento de HOME/suspensão. No PS5, o ciclo de vida do título precisa ser resolvido à parte.

## 5. Onde colocar `MKW_PLATFORM_PS5`

Sugestão: `MKW_CONSOLE` = Switch ou PS5 (CMake e macro C++). `__linux__`/POSIX continua por guarda própria.

**Compartilháveis sob "console"**
- `src/updates.cpp`, `src/discord_presence.cpp`
- `src/main.cpp`: sem `--probe-disc`/`--save-dir`, argv, Wii Remote desligado, tamanho do display
- `include/platform/local_control_socket.h`
- `CMakeLists.txt`: flat OFF, sem JIT
- `cmake/Layout.cmake`: PGO proibido, `-ffunction-sections`
- `aurora/cmake/AuroraSDL3Patches.cmake`: aceitar driver sem conformidade, `SDL_DYNAMIC_API 0`

**Só PS5**
- Build: `cmake/PS5.cmake` ou o `prospero.cmake` do SDK; `CMakeLists.txt` (detecção, libco, mbedTLS); `cmake/PublicProducts.cmake` (RADV, empacotamento)
- SDL/GPU: `aurora/cmake/AuroraSDL3Patches.cmake` (ramo PS5), drivers SDL de vídeo/áudio/joystick em `ps5/`, `aurora/extern/CMakeLists.txt` (abseil, se precisar)
- Plataforma: arquivo de cola em `ps5/` (análogo ao `horizon.c`), `src/platform/host_platform.cpp`, `src/host_context.cpp`, `src/lean_window.cpp`, `src/memory.cpp`, `include/host_fault_context.h`
- Rede e cripto: `src/netplay/net_socket.cpp`, `src/hle/net/network_ssl.cpp`, `include/wii_es_crypto.h`
- A decidir depois do primeiro build: itens da seção 2.3, `src/audio_backend.cpp`, `src/hle/storage/nand_fs.cpp`, `src/hle/vi.cpp`, `game_switch/game_switch.cpp`

## 6. Não verificado

- Se o alvo Switch compila hoje, e se roda em hardware (há comentários sobre hardware e Ryujinx, sem artefato).
- Origem e versão do Mesa NVK para Horizon.
- Se o abseil compila no PS5 sem patch.
- `mmap`/`shm_open`/`mprotect`, entropia, `getrusage` e rename no título PS5.
- Código do SDL em si (não lido): `SDL_Vulkan_Display_CreateSurface` na versão fixada pelo Aurora, e o que cada subsistema faz sem backend.
- Se `SDL_WINDOW_VULKAN` é aplicado: `aurora/lib/window.cpp:408-413` depende de `DAWN_ENABLE_BACKEND_VULKAN`, cuja definição não achei.
- Nome do símbolo de entrada exportado pelo arquivo RADV atual (visto só no WindWakerHD).
- Efeito dos pontos da seção 2.3.
