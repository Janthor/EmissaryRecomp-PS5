# Inventário de APIs de sistema para o port PS5

Base: leitura de `wiicompiled/{runtime,aurora-main}` (commit `1db3728`) e do SDK em `ref/PS5_PayloadSDK`. Nada deste documento foi executado no console; o que o portão gráfico provou está em `gpu-gate.md`.

Revisado pelo arquiteto em 2026-12-28. As afirmações que mudam decisões (seções 3 e 4, libco, patch de conformidade, `FATAL_ERROR` do CMake) foram conferidas na fonte. As demais linhas das tabelas são leitura de um agente, sem segunda conferência.

Convenções:

- Caminhos relativos a `wiicompiled/`. `rt/` = `runtime/`, `au/` = `aurora-main/lib/`, `SDK/` = `ref/PS5_PayloadSDK/`.
- Stubs: `libkernel*` = `SDK/sce_stubs/libkernel.c` e variantes. "camada" = `SDK/platform/` (fork do SDK com `libps5platform`, medida no FW 12.09, `SDK/platform/docs/PROBE.md:19`; não no 14.42).
- "Stub presente" só prova que o símbolo linka. Não prova que funciona num processo de homebrew.
- Horizon: "sim" = há caminho próprio; "não" = não há; "n/a" = o Switch usa o mesmo código ou não precisa.

## 1. Resumo

O alvo `x86_64-sie-ps5` define `__FreeBSD__`, `__unix__` e `__PROSPERO__`, e não define `__linux__` (verificado com `clang -dM`). O toolchain do SDK usa `CMAKE_SYSTEM_NAME FreeBSD` (`SDK/host/`). Todo `#if defined(__linux__)` fica fora.

A build lean (padrão) **não precisa de tratador de falhas para detectar escritas** (seção 3). O risco alto do plano muda de lugar: passa a ser a memória (seção 4).

### Arquivos que precisam de trabalho, por classe

Contagem dos arquivos ou grupos com nome nas tabelas, cada um na classe mais pesada. É um piso, não um total garantido.

| Classe | Itens | Quais |
|---|---|---|
| substituir | 8 | `host_platform.cpp`, `audio_backend.cpp`, `au/window.cpp`, `au/input.cpp`, `AuroraSDL3Patches.cmake`, `sdl-horizon/` (equivalente PS5), `net_socket.cpp` (parte `popen`/`curl`), `netplay_start.cpp` |
| adaptar | 10 | `rt/CMakeLists.txt`, `lean_window.cpp`, `host_context.cpp`, libco, `host_fault_context.h`, `ppc_isa_fpenv.h`, `au/system_info.cpp`, `au/gpu/gpu.cpp`, `au/gfx/pipeline_cache.cpp`, `aurora-main/extern/CMakeLists.txt` |
| desligar | 12 | `guest_flat_memory.cpp`, `huge_text.cpp`, `updates.cpp`, `discord_presence.cpp`, `music_attenuation.cpp`, `wii_remote_input.cpp`, `shader_d3d12.cpp`, `display_refresh.cpp`, `src/jit/`, `brawl_online_ipc.cpp`, `engine_loader.cpp`, arquivos macOS |
| verificar no console | 8 grupos | netplay (`net_socket.cpp`), `hle/net/*`, TLS e cripto, filesystem/NAND, `det_clock.cpp`, `save_states.cpp`, `thread_local`, `input_expr.cpp` |

### Os 10 itens de maior risco

1. **Orçamento de memória da janela lean.** No caminho POSIX, MEM1 espelhada e os "buracos" usam `shm_open`, cobrado da memória flexível (403 MiB livres). A soma de pior caso passa disso (seção 4).
2. **O build não configura nem compila.** `rt/CMakeLists.txt:39-55` só aceita Windows, macOS, Switch, Android e Linux (`FATAL_ERROR` para FreeBSD). `rt/src/host_context.cpp:28-38` dá `#error`. `rt/src/lean_window.cpp:137` usa `MAP_NORESERVE`, que o header do SDK não define (`SDK/include/freebsd/sys/mman.h:74` reserva o valor).
3. **Troca de fibras (libco).** Com clang, `libco.c:1-5` liga `LIBCO_MPROTECT`; `amd64.c:104-114` faz `mprotect` RX numa página da própria imagem (16 KiB no PS5). O `mprotect` roda uma vez, na primeira fibra (`amd64.c:127-130`); o stub que ele libera roda em toda troca de thread do guest.
4. **Gráficos.** Não há janela nem WSI Vulkan para PS5 no projeto; é preciso um driver de vídeo SDL sobre PS5_Vulkan, no molde de `SDL_horizonvulkan.c`.
5. **SDL3 para PS5.** Vídeo, áudio e gamepad não vêm do SDK (só há stubs Sce). Precisa de drivers.
6. **Estado de ponto flutuante inicial.** O PS5 inicia com MXCSR 0x9fe0 (FTZ e DAZ ligados, `PROBE.md`). O runtime só ajusta esses bits na primeira troca de contexto (`rt/include/isa/ppc_isa_fpenv.h:63-80`). Risco de determinismo PS5 contra PC. Com o CRT e a camada do PS5_Vulkan, o teste no 14.42 mediu 0x1f80 no `main` e em threads novas (`gpu-gate.md`); basta usar esse CRT e conferir no boot.
7. **Locale "C" com ponto decimal vazio** (`PROBE.md`): `strtod` em `rt/src/input_expr.cpp:270` e parsers de config podem ler errado.
8. **Pilhas.** Threads criadas sem tamanho de pilha têm 64 KiB no console (`PROBE.md:268-284`); a camada `libps5platform` as troca por 2 MiB em memória direta (`SDK/platform/src/threads.c:6-19`). Cada fibra pede 8 MiB por `mmap` (`rt/src/fiber_manager.cpp:276`); cobrança na memória flexível não verificada.
9. **13 CPUs, não 16.** `sysconf` responde 16, a afinidade é 0x1fff (`PROBE.md`). Os pools usam `hardware_concurrency()` (`au/gfx/pipeline_cache.cpp:680,694`, `rt/src/disc/wia_reader.cpp:385`).
10. **Desempenho do rollback.** `SnapshotJobs` usa 6 helpers fixos (`rt/include/brawl_snapshot_jobs.h:14`); não medido no PS5.

## 2. Tabelas por área

### 2.1 Memória do guest, mprotect e falhas

| arquivo:linha | API | Para que serve | Horizon? | Classe | Nota |
|---|---|---|---|---|---|
| `rt/src/lean_window.cpp:136-144` | `mmap(PROT_NONE, MAP_NORESERVE)`, `mprotect` | reservar 1 GiB e dar backing privado | sim (`:123-125`, `svcMapMemory`) | adaptar | `MAP_NORESERVE` ausente. `mprotect` em `libkernel*`. Comportamento de commit sobre reserva `PROT_NONE` por `mmap`: não verificado |
| `rt/src/lean_window.cpp:146-183` | `memfd_create` (Linux) ou `shm_open`+`mmap(MAP_FIXED)` | várias vistas da mesma memória (MEM1) | não (devolve erro, `:127-130`) | adaptar | PS5 cai no ramo `shm_open`. Há stub; a camada usa `SHM_ANON`. `mkstemp` é o fallback |
| `rt/src/lean_window.cpp:185-187`; `rt/src/memory.cpp:871-879` | `mprotect` | buracos somente leitura; store view | não | funciona | store view não existe no PS5 (linha abaixo) |
| `rt/src/memory.cpp:1019-1037` | `sysconf`, `getenv` | liga alias e store view só em Linux/Windows | sim (`alias=false`) | funciona | PS5 cai em `alias=false`, o mesmo do Switch, mas com espelhos compartilhados |
| `rt/src/host_context.cpp:215-247` | `mmap`, `mprotect` (guarda) | pilha de fibra AArch64 | sim (heap, `:201-213`) | n/a | ramo não usado em x86 |
| `rt/src/host_context.cpp:390-399,423` | `mmap`, `munmap` | pilha de fibra x86 | n/a | funciona | sem página de guarda neste ramo |
| `rt/src/main.cpp:1384-1399,1544-1546` | `sigaction(SIGSEGV/SIGBUS)` | relatório de falha e recuperação do flat memory | sim (desligado, `:1544`) | funciona | stub presente; a camada mostrou SIGSEGV entregue. Na lean serve só para diagnóstico |
| `rt/include/host_fault_context.h:29-37,100-122` | `ucontext_t`, `REG_TRAPNO` | decodificar a falha | n/a | adaptar | PS5 vira `Platform::Unknown`: nada é recuperável. Usar `mc_rip` do `sys/_ucontext.h` do fork (`PROBE.md:59`) |
| `rt/src/guest_flat_memory.cpp:345-347,411,597-659` | `mprotect`, falhas | build flat (`MKW_FLAT_MEMORY=ON`, padrão OFF, `rt/CMakeLists.txt:83`) | sim (forçado OFF, `:84-87`) | desligar | não usar no PS5 |
| `rt/src/platform/huge_text.cpp:127-159` | `madvise`, `mremap`, `MADV_COLLAPSE` | texto em huge pages | n/a (`main.cpp:1547`, só Linux) | desligar | não existe `mremap` no SDK |
| `au/dolphin/os/OSMemory.cpp:37-67` | `VirtualAlloc` sob `_WIN32` | arena do SDK | n/a | funciona | ramo não Windows em `:65` |

### 2.2 Fibras e contexto

| arquivo:linha | API | Para que serve | Horizon? | Classe | Nota |
|---|---|---|---|---|---|
| `rt/src/host_context.cpp:28-38,300-455` | libco (`co_derive`, `co_switch`) | threads cooperativas do guest | sim (assembly AArch64, `:105-298`) | adaptar | basta incluir `__PROSPERO__` no ramo x86; ver linha abaixo. Trocar por assembly próprio é a alternativa |
| `rt/third_party/libco/libco.c:1-5`, `amd64.c:104-114` | `mprotect` RX, `sysconf(_SC_PAGESIZE)` | tornar executável o stub de troca | n/a | adaptar | verificar no console; alternativa: `section(text)` (remover `LIBCO_MPROTECT`) |
| `rt/src/host_context.cpp:44-49` | asm `%rsp` | ler a pilha | sim | funciona | |
| `rt/src/fiber_manager.cpp:47,276-277,418-431` | fibras, MXCSR por contexto | escalonador do guest | n/a | funciona | 8 MiB por fibra |
| `rt/src/save_states.cpp:298-304`; `fiber_manager.cpp:588-589` | pilha viva | save states | n/a | verificar no console | depende do layout da pilha |

### 2.3 Threads e sincronização

| arquivo:linha | API | Para que serve | Horizon? | Classe | Nota |
|---|---|---|---|---|---|
| `au/aurora.cpp:386,1477`; `au/gx/gx_worker.cpp:537`; `au/gfx/pipeline_cache.cpp:763`; `au/gfx/minimal_texture.cpp:352`; `au/gx/frame_interpolation.cpp:114` | `std::thread`, `mutex`, `condition_variable`, `atomic::wait` | render, apresentação, shaders | sim (`horizon.c:465-470`, wrap de `pthread_create`) | funciona | `pthread_create` em `libkernel*`; libc++ no SDK (`SDK/libcxx.sh`). `atomic::wait` no PS5: não verificado |
| `rt/src/hle/audio/ax_mix.cpp:1398`; `axfx_native.cpp:2534`; `g3d_native.cpp:1499`; `storage/dvd.cpp:316,381`; `disc/wia_reader.cpp:387`; `save_states.cpp:174`; `main.cpp:763-787` | `std::thread` | mixagem, efeitos, E/S, log | n/a | funciona | threads `detach` que nunca terminam: conferir saída do processo |
| `rt/include/brawl_snapshot_jobs.h:14-37` | pool de 6 helpers | snapshots do rollback | n/a | funciona | fixar afinidade é opcional |
| `au/gx/gx_worker.cpp:23-25,419-421` | `pthread_setname_np` | nome da thread | n/a (só Linux) | funciona | fica fora no PS5; existe `pthread_set_name_np` (`libkernel*`) |
| `au/aurora.cpp:1382`; `au/gfx/pipeline_cache.cpp:641` | `SDL_SetCurrentThreadPriority` | prioridade | sim (`AuroraSDL3Patches.cmake:250-256`) | verificar no console | |
| `au/gfx/pipeline_cache.cpp:680,694`; `au/gx/frame_interpolation.cpp:108` | `hardware_concurrency` | dimensionar pools | n/a | adaptar | ver risco 9 |
| 40+ arquivos (ex.: `rt/src/hle/gx/gx_dl.cpp`, `rt/src/ppc_interpreter.cpp`) | `thread_local` | estado por thread | sim (`horizon.c:243`, emutls) | verificar no console | TLS emulada (`PROBE.md`): +3,4 ns por acesso. A camada corrige destrutores de `thread_local`. Medir o custo nos caminhos quentes |
| `rt/include/guest_thread_guard.h` | `pthread_mutex_lock` | guarda de thread do guest | n/a | funciona | |
| `rt/include/brawl_snapshot_job.h:49-52` | `pause`/`yield` | espera ativa | sim | funciona | |

### 2.4 Tempo

| arquivo:linha | API | Para que serve | Horizon? | Classe | Nota |
|---|---|---|---|---|---|
| `rt/src/det_clock.cpp:26,128-162,230-232` | `steady_clock`, `sleep_until`, `sleep_for` | pacing e netplay | n/a | verificar no console | `nanosleep` em `libkernel*`; precisão do sono não verificada. `clock_nanosleep` não tem stub (a camada fornece) |
| `rt/src/hle/vi.cpp:368-372`; `hle/os/os_sleep.cpp:27-29`; `hle/os/os_alarm.cpp:155-156` | `steady_clock` | VI, sleeps e alarmes do guest | n/a | funciona | |
| `rt/src/ppc_interpreter.cpp:134` | `__builtin_ia32_rdtsc` | perfil do interpretador | n/a | funciona | |
| `au/gx/command_processor.cpp:46-50` | `cntpct_el0` | perfil no Switch | sim | n/a | |
| `rt/src/hle/insn_count.cpp:13-16,59,95-101` | `perf_event_open`, `rdpmc` | contador de instruções | n/a | funciona | protegido por `__linux__`: fica fora |

### 2.5 Arquivos e caminhos

| arquivo:linha | API | Para que serve | Horizon? | Classe | Nota |
|---|---|---|---|---|---|
| `rt/src/platform/host_platform.cpp:51-68` | `readlink("/proc/self/exe")` | caminho do executável | sim (`:71`) | substituir com constante (`/app0` ou `/data/...`) | no PS5 cai em `nullopt` |
| `rt/src/platform/host_platform.cpp:103-134` | `XDG_DATA_HOME`, `HOME`, `current_path` | pasta de dados | não | adaptar | definir pasta em `/data`; título em sandbox precisa de elevação (`SDK/platform/docs/ELEVATION.md`) |
| `rt/include/runtime_config.h`, `nand_path.h`, `save_key.h`, `dvd_root.h`; `rt/src/hle/storage/*.cpp`; `au/card/*`; `au/gfx/{dds_io,png_io,texture_replacement}.cpp` | `std::filesystem`, `fopen` | NAND, saves, disco, mods | sim (`horizon.c:409-463`, wraps de diagnóstico) | verificar no console | a camada diz que o console recusa `access` e que `statvfs` precisa de substituto (`libc.h`); testar `directory_iterator` e `space` |
| `rt/src/hle/storage/nand_api.cpp:92,227` | `create_hard_link`, rename atômico | publicar saves | sim (`nand_fs.cpp:120-180`) | verificar no console | hard link em `/data` não verificado; há fallback |
| `rt/src/hle/storage/nand_async.cpp:263,290` | `fsync` (arquivo e diretório) | durabilidade do save | n/a | funciona | stub em `libkernel*` |
| `rt/src/hle/storage/nand_fs.cpp:109`; `sd_card.cpp:99` | `_wfopen` | Windows | n/a | n/a | |
| `rt/src/netplay/font_file_map.cpp` | `mmap` de arquivo | fonte dos menus | n/a | verificar no console | |
| `rt/src/main.cpp:233-277` | prefetch da imagem | só Windows | n/a | n/a | |
| `au/system_info.cpp:286-295,371` | `/proc/cpuinfo`, `sysctlbyname` | info do sistema | não | adaptar | `linux`/`__APPLE__` ficam fora; PS5 cai no `#else` (`:371`) |

### 2.6 Rede

| arquivo:linha | API | Para que serve | Horizon? | Classe | Nota |
|---|---|---|---|---|---|
| `rt/include/platform/socket.h:9-71` | sockets BSD, `fcntl`, `SO_NOSIGPIPE`, `TCP_NODELAY` | base comum | sim | funciona | `socket` em `libkernel*`; `SO_NOSIGPIPE` no header |
| `rt/src/netplay/net_socket.cpp:156,179-210,723,850-857` | `getaddrinfo`, UDP, `poll`, `bind` | netplay lockstep | sim (`:33,913`) | verificar no console | `getaddrinfo` só tem stub em `libScePosixForWebKit`; o `ps5_getaddrinfo` da camada só devolve `EAI_FAIL` |
| `rt/src/netplay/net_socket.cpp:920-938` | `getifaddrs` | IPs locais e broadcast | sim (`gethostid`, `:913-919`) | verificar no console | stub em `libSceLibcInternal` |
| `rt/src/netplay/net_socket.cpp:425-443` | `mkstemp`, `popen("curl")` | hello do matchmaker | sim (`horizon.c`, `popen`) | substituir | sem `popen`/`curl` no PS5 |
| `rt/src/brawl_rollback_udp.cpp:29-64` | UDP | rollback | n/a | funciona | |
| `rt/src/hle/net/network_core.cpp:286-430`, `network_socket.cpp`, `network_deferred.cpp` | BSD sockets, `select`, `poll` | rede do jogo (IOS) | n/a | verificar no console | conferir códigos `errno` FreeBSD em `network_core.cpp:165-245` |
| `rt/src/hle/net/network_ssl.cpp:20-26,617` | Mbed TLS (entropia do SO) | SSL do jogo | sim (`mbedtls-horizon.h`, `rt/CMakeLists.txt:301`) | verificar no console | fonte de entropia e raízes CA |
| `rt/include/platform/local_control_socket.h:9,39-90`; `rt/src/brawl_online_ipc.cpp:93-96` | TCP loopback, `AF_UNIX` | controle pelo launcher externo | sim (desligado) | desligar | só com `BRAWL_ONLINE_IPC` |
| `rt/include/wii_es_crypto.h:158-169` | Crypto++ `AutoSeededRandomPool` (`/dev/urandom`, `third_party/cryptopp/osrng.cpp:166`) | assinaturas ES | sim (`:26`, `randpool`) | verificar no console | `/dev/urandom` visível ao título? |

### 2.7 Áudio

| arquivo:linha | API | Para que serve | Horizon? | Classe | Nota |
|---|---|---|---|---|---|
| `rt/src/audio_backend.cpp:167-210,235-345` | `SDL_AudioStream`, `SDL_OpenAudioDeviceStream` | saída de áudio | sim (libnx `audout`, `:181-200,346-348`) | substituir | driver SDL PS5 ou `libSceAudioOut` (há stub) no molde do Horizon |
| `rt/src/music_attenuation.cpp:207-480` | `dlopen` libdbus, MPRIS | baixar a música quando há outro player | não se aplica | desligar | ramo `__linux__` fica fora |
| `rt/src/external_audio_macos.cpp`, `display_timing_macos.cpp` | macOS | | n/a | desligar | fora do build |

### 2.8 Entrada

| arquivo:linha | API | Para que serve | Horizon? | Classe | Nota |
|---|---|---|---|---|---|
| `au/input.cpp:88-90,402,600-622` | `SDL_Init(JOYSTICK\|GAMEPAD\|HAPTIC)`, SDL gamepad | DualSense como pad GameCube | sim (SDL com backend Horizon) | substituir | driver de joystick SDL sobre `libScePad` (há stub) |
| `rt/src/controller_mapping_wizard.cpp:80`, `input_bindings.cpp:261`, `keybinds.cpp` | SDL e arquivos | mapeamento | n/a | funciona | depende das pastas de 2.5 |
| `rt/src/wii_remote_input.cpp:560-600,732`; `main.cpp:1792-1797` | SDL hidapi Wii, `/dev/hidraw` | Wii Remote Bluetooth | sim (desligado) | desligar | usar `ConfigureSdlHints(false)` |
| `rt/src/hle/input/pad.cpp:293-303` | `std::thread` de saída, `getenv` | testes por script | sim | funciona | |

### 2.9 Janela, SDL e Vulkan

| arquivo:linha | API | Para que serve | Horizon? | Classe | Nota |
|---|---|---|---|---|---|
| `au/window.cpp:458,547-582` | `SDL_CreateWindowWithProperties`, hints | janela | sim (driver dummy + patch) | substituir | driver de vídeo SDL PS5 |
| `aurora-main/cmake/AuroraSDL3Patches.cmake:137-256`; `cmake/sdl-horizon/SDL_horizonvulkan.c` | threads, timers, fs, Vulkan `VK_NN_vi_surface` | plataforma SDL | sim (é o próprio) | substituir | escrever o equivalente PS5 (WSI do PS5_Vulkan) |
| `au/gpu/gpu.cpp:2134-2148` | `SDL_CreateGPUDevice` (SPIR-V) | dispositivo | sim (patch "accept NVK", `:210-220`) | adaptar | conferir se RADV informa versão de conformidade |
| `au/gpu/gpu.cpp:777-849,1873,2026` | `SDL_Vulkan_LoadLibrary`, `vkGetInstanceProcAddr` | dados do dispositivo | sim (driver ligado estaticamente) | adaptar | |
| `au/gfx/pipeline_cache.cpp`, `au/gpu/spirv_cache.cpp` | arquivos, threads | cache de shaders | n/a | adaptar | pasta gravável e pilha das threads de compilação |
| `au/gpu/shader_d3d12.cpp`; `au/gpu/gpu.cpp:2103-2123`; `au/aurora.cpp:624-660` | D3D12, `GetProcAddress` | Windows | n/a | desligar | |
| `rt/src/display_refresh.cpp:76,202` | `LoadLibraryW`, gdi32 | taxa de atualização no Windows | n/a | desligar | ramo Windows |
| `aurora-main/extern/CMakeLists.txt:63-231` | abseil, xxhash, fmt, libpng | dependências | sim (`abseil-horizon.patch`, `:86-89`) | adaptar | abseil em FreeBSD/PS5 não verificado |

### 2.10 Processo, dlopen, updater, Discord

| arquivo:linha | API | Para que serve | Horizon? | Classe | Nota |
|---|---|---|---|---|---|
| `rt/src/updates.cpp:62,84-85,107-129` | `system`, `curl` | atualizador | sim (desligado) | desligar | |
| `rt/src/discord_presence.cpp:333-370` | `AF_UNIX` | Discord | sim (desligado) | desligar | |
| `rt/src/netplay/netplay_start.cpp:140-160` | `fcntl`, `execv` | reiniciar o jogo para o netplay | sim (`horizon.c`, `execv`) | substituir | precisa decidir como o título se relança; `execv` tem stub, comportamento não verificado |
| `rt/src/main.cpp:1511-1545,1582` | `argv` | opções de launcher | sim | desligar | |
| `rt/src/product/engine_loader.cpp` | `GetProcAddress` | loader Windows | n/a | desligar | removido em `rt/CMakeLists.txt:526` |
| `rt/include/hang_dump_helper.h` | `GetProcAddress` | dump de travamento (Windows) | n/a | desligar | |
| `rt/src/memory.cpp:104-105,930-931` | `backtrace` | só com `MKW_FALLBACK_STATS` ou depuração | n/a | funciona | a camada tem `ps5_backtrace` |
| `getenv`/`setenv` (cerca de 80 arquivos) | `BRAWL_*` | chaves de diagnóstico | sim (`horizon.c:103`) | funciona | num título não há ambiente: tudo fica no padrão |

### 2.11 JIT

| arquivo:linha | API | Para que serve | Horizon? | Classe | Nota |
|---|---|---|---|---|---|
| `rt/CMakeLists.txt:107-131,480-482` | opção `MKW_JIT` | só Linux/Windows x86-64 | sim (OFF) | desligar | sai OFF sozinho no PS5 |
| `rt/src/jit/jit_exec_memory.cpp:72-96,115,247-299` | `mmap(RWX)`, `mprotect`, `madvise` | memória de código | sim (excluído) | desligar | a camada mostrou RWX em memória direta (`PROBE.md`), se o plano quiser rever |
| `rt/src/jit/jit_x64_mem.cpp:145-199` | `sigaction`, `REG_RIP`, patch de código | store view | sim (excluído) | desligar | |
| `rt/src/ppc_interpreter.cpp` | interpretador | código sem tradução | sim | funciona | |

### 2.12 CPU e ISA

| arquivo:linha | API | Para que serve | Horizon? | Classe | Nota |
|---|---|---|---|---|---|
| `rt/CMakeLists.txt:63-80` | `-march=x86-64-v3 -mno-vzeroupper` | baseline AVX2/FMA | n/a (ARM) | funciona | Zen 2 cobre v3; manter `-mno-vzeroupper` |
| `rt/src/host_cpu_baseline.cpp:6-40`; `rt/include/host_isa_features.h:50-70` | `cpuid`, `xgetbv`, construtor, `write` | recusar CPU antiga | n/a | funciona | |
| `rt/include/isa/ppc_isa_fpenv.h:40-90`; `rt/src/host_fma.cpp:185,223`; `rt/src/hle/game_natives.cpp:287-299` | MXCSR | float do Gekko | sim (FPCR) | adaptar | zerar para 0x1f80 no início de cada thread (`ps5_fp_ieee`); ver risco 6 |
| `rt/src/disc/wii_aes.cpp:37-51` | `cpuid`, `__builtin_cpu_supports` | AES-NI/AVX | sim | funciona | |
| `rt/src/hle/audio/{ax_mix_kernels.h,axfx_native.cpp}`, `hle/gecko_handler.cpp` | intrínsecos SSE/AVX | kernels | sim | funciona | |

### 2.13 Bibliotecas em `runtime/third_party`

| Biblioteca | O que pede do SO | Classe |
|---|---|---|
| libco | `mprotect`, TLS (ver 2.2) | adaptar |
| gekkonet (+ compat) | só `<chrono>` e `<random>` nos includes vistos; transporte é do chamador | funciona |
| cryptopp | `/dev/urandom` | verificar no console |
| mbedTLS (baixada pelo CMake, `rt/CMakeLists.txt:284-310`) | entropia, relógio | verificar no console |
| fatfs | E/S de bloco fornecida pelo runtime | funciona |
| pugixml, toml11, stb_image, stb_vorbis, zstd | libc | funciona (ver risco 7 para floats) |
| xbyak | só o JIT | desligar |

## 3. Detecção de escrita

### Quem escolhe o quê

| Opção | Padrão | Efeito | Onde |
|---|---|---|---|
| `MKW_FLAT_MEMORY` | OFF | única build que detecta escrita por proteção de página e falha | `rt/CMakeLists.txt:83` |
| `MKW_LEAN_MEMORY` | ON quando flat OFF | toda detecção por software | `:93-101` |
| `MKW_LEAN_DIRTY_MARKS` | ON | cada store do guest grava 2 bytes no mapa de sujeira; OFF impede o rollback | `:136,172-173`; `rt/src/brawl_rollback.cpp:195-198` |
| `MKW_JIT` | ON só Linux/Windows | traz a store view, que usa falhas | `:107-115` |

### São três mecanismos independentes

**a) Store policy (serve ao `GuestCodePatch`).** Um byte por página de 4 KiB, dentro da janela (`memory_access.h:68-69`). O store testa o byte (`:96-102`). Marcada, segue para `Memory::Write*`, que chama `RecompMod::HandleExecutableWrite` (`memory.cpp:937`), que chama `GuestCodePatch::NoteWrite` (`recomp_mod_loader.cpp:383`). `NoteWrite` marca a página como pendente (`guest_code_patch.cpp:696-734`) e `Sync` compara com os bytes originais (`:932-958`).

- A tabela é montada por `RefreshLeanStorePolicy` (`memory.cpp:318-396`): fora das regiões, MMIO, primeira página da MEM1, tabelas do runtime, código guardado e a página anterior a ele.
- O código só é guardado depois que um mod que altera código fica ativo (`rt/include/guest_code_patch.h:3-5`; `guest_code_patch.cpp:669-693`; chamadores em `hle/gecko.cpp:343-344` e `hle/brawl_modules.cpp:269`).
- A granularidade de 4 KiB é de software. A página de 16 KiB do PS5 não interfere.
- Stores de pilha provados pelo tradutor pulam a policy (`memory_access.h:1062-1076`, `LeanStoreRamBody`).

**b) Dirty marks (servem ao rollback).** Um byte por 64 bytes do guest em `base + 0x3E000000` (`memory_access.h:68`; `memory.cpp:1062-1063`). O store grava `0x0101` sem desvio (`memory_access.h:104-107`; `brawl_dirty_memory.h:86-99`). `BrawlDirtyMemory::Mark` cobre o caminho verificado, o interpretador e os nativos (`brawl_dirty_memory.h:137-146`; `memory.cpp:183,934`); `MarkHost` cobre ponteiros do host (`:164-171`). `WriteWatch` varre e limpa as fatias (`brawl_write_watch.h:292-406`). O próprio header diz: "Explicit portable instrumentation, not OS page protection" (`:207-208`).

- Espelhos da MEM1 dividem a mesma fatia de marcas, mapeada como memória compartilhada (`memory.cpp:737-823`).
- Escrita nativa por `GetPointer` sem `Mark`/`MarkHost` não é vista. A instrumentação é manual; a verificação é `BRAWL_SNAPSHOT_VERIFY` (`brawl_rollback.cpp:229,392`).
- O interpretador e o Gecko também leem as marcas para validar cache (`brawl_dirty_memory.h:27-32`; `ppc_interpreter.cpp:1564`; `gecko_handler.cpp:256`). Com marcas OFF esses trechos saem por `#if`. Para o PS5, manter ON.

**c) Falha de página.** Só no flat memory (`guest_flat_memory.cpp:628-659`) e na store view do JIT (`jit_x64_mem.cpp:145-199`; `lean_window.h:57-66`). Nenhum dos dois existe na build PS5.

### Resposta

**A build lean com dirty marks não precisa de `mprotect` nem de tratador de falhas para detectar escritas**, nem para o `GuestCodePatch` nem para o rollback. O Switch roda assim (`memory_access.h:36-37`, "no page table and no fault handler"; `rt/CMakeLists.txt:89-90`).

`mprotect` ainda aparece na lean para: dar backing à reserva (`lean_window.cpp:141-143`), tornar os buracos somente leitura (`memory.cpp:877-879`) e o libco. São proteção e alocação, não detecção.

O que se perde sem tratador: um load do guest num endereço sem backing encerra o processo (`memory.cpp:405-407`). No PS5 os buracos passam por `shm_open`; se o mapeamento funcionar (não verificado), o comportamento é o do PC.

Ressalva: que o rollback rode sem o JIT num console é inferência do código. O PLANO.md registra que ele nunca foi visto rodando no Switch.

## 4. A janela lean de 1 GiB

### O que o código pede

| Necessidade | Detalhe | Onde |
|---|---|---|
| Reserva | 64 KiB + 1 GiB + 64 KiB de guarda sem alias. Com alias: cerca de 5 GiB (não se aplica ao PS5) | `memory.cpp:1038-1041` |
| Endereço fixo | **Não.** Base qualquer, guardada em `g_leanBase`. Precisa de mapeamento fixo **dentro** da reserva | `lean_window.cpp:137,177`; `lean_base.cpp:8-10` |
| Granularidade | 64 KiB | `memory_access.h:55` |
| Vistas da mesma memória | MEM1 (banco de 32 MiB) em 4 offsets, e as marcas idem | `memory.cpp:742-823`; `guest_memory_map.h:9-11,35` |
| Buracos | um objeto de 8 MiB em muitas vistas somente leitura, até `0x20040000`. Opcional: se falhar, só registra | `memory.cpp:833-875` |
| Memória privada | MEM2 (banco de 80 MiB), MMIO 32 MiB, policy, mapa de marcas | `memory.cpp:1055-1077`; `guest_memory_map.h:36` |
| Zerada | backing novo deve ler zero | `memory.cpp:742-750` |
| Huge pages | **Não exigidas.** Só o Switch alinha a 2 MiB; `huge_text` e o JIT são Linux | `horizon.c:324` |

### Orçamento (pior caso, estimativa por leitura)

MEM1 4×32 = 128 MiB de vistas, MEM2 80, MMIO 32, buracos até cerca de 272 de espaço de endereço. O `shm.h` da camada afirma que **cada vista de um objeto POSIX é cobrada da memória flexível** (403 MiB livres, `PROBE.md:24`). Se for assim para as vistas espelhadas e os buracos, não cabe. Não verificado quanto é cobrado de páginas nunca tocadas.

### Candidatos no PS5 (não verificados neste firmware nem neste projeto)

| Candidato | Uso | Evidência |
|---|---|---|
| `sceKernelReserveVirtualRange` | reservar a janela | camada: `placement.c:83`; faixas grandes a partir de 0x10_0000_0000 (`PROBE.md`) |
| `sceKernelAllocateDirectMemory` + `sceKernelMapDirectMemory(MAP_FIXED)` | backing e várias vistas, sem cobrar da flexível | camada: `shm.c:95-132`; "4 GiB of guest memory beside 1 GiB of code" (`PROBE.md:64`) |
| `ps5_shm_create/map`, `ps5_vrange_commit` | equivalem a `MapSharedViews` e `Commit` | `platform/include/ps5platform/shm.h`; usados por emuladores do mesmo autor, segundo o header |
| `sceKernelMprotect` | buracos | `libkernel*` |

`ps5_shm` é o encaixe direto em `lean_window.cpp` (cinco funções: `Reserve`, `Commit`, `MapSharedViews`, `Protect`, `MapShared`). Conferir a licença (o header diz GPL-3.0-or-later) contra a do projeto. Mapeamento sem endereço cai na janela de GPU (`PROBE.md`), então passar sempre um hint.

## 5. Não verificado

- Se `mmap(PROT_NONE)` + `mprotect` e `mmap(MAP_FIXED)` de `shm` funcionam num título. A camada só mediu as chamadas `sceKernel*`.
- Cobrança de memória flexível por `mmap` anônimo (pilhas de 8 MiB) e por vistas `shm` não tocadas.
- Orçamento de memória de um payload por `elfldr` contra o de um título instalado. O `PROBE.md` mediu um título.
- `mprotect` RX em página da própria imagem (libco) no FW 14.42.
- SDL3 para PS5: não há no SDK. Os drivers dos ports citados no PLANO.md não foram lidos.
- Se o RADV atende o SDL_GPU. O WSI (`VK_KHR_display`) funciona no 14.42: `gpu-gate.md`.
- Precisão de `sleep_until`, prioridade de thread, `atomic::wait`.
- Se abseil, fmt, Crypto++ e Mbed TLS compilam para `x86_64-sie-ps5`.
- `std::filesystem` em `/data` (hard link, rename sobre arquivo existente, `directory_iterator`).
- Rede: broadcast, `getifaddrs`, `getaddrinfo`, `errno`.
- Se há `#include` de headers só de Linux sem guarda em arquivos que o grep não marcou. Só a compilação mostra.
- Os arquivos com muitos nativos (`hle/*`) não foram auditados quanto a escritas sem `Mark`.
- `au/exclusive_mode.hpp`, `runtime/game_switch/`, `runtime/tools/`, `aurora-main/tests` ficaram fora.
