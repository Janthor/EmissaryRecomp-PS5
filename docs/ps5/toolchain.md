# Toolchain: PC Linux e PS5

Medido em 2026-12-28 na máquina de desenvolvimento: CachyOS, 12 threads, 15 GB de RAM (cerca de 4 GB livres durante os testes), clang 23.1.7, CMake e Ninja do sistema. Commit base `1db3728` (v0.7.40).

`<raiz>` é a pasta que contém `EmissaryRecomp/` e `ref/`.

## 1. O que foi provado e o que falta

| Etapa | Situação |
|---|---|
| Tradutor (C#) no PC | Compila, 0 avisos e 0 erros |
| Runtime + Aurora + testes no PC, sem o jogo | Compila, com 4 executáveis de teste quebrados no upstream (seção 3) |
| Traduzir o Brawl e ligar o jogo no PC | Traduz, compila, liga e joga (seção 4) |
| Tempo e RAM do build completo do jogo | Medido (seção 4) |
| SDK do PS5 + RADV + título | Compila e roda no FW 14.42 (`gpu-gate.md`) |
| Runtime do EmissaryRecomp para PS5 | Compila com Aurora e SDL3, sem o jogo (seção 5). Fibras, memória, arquivos e SDL_GPU rodam no console; o resto não foi testado lá |

## 2. Medidas

| Passo | Tempo | Disco | Observação |
|---|---:|---:|---|
| `tools/build.py` até pedir o disco | 16,5 s | 574 MB (.NET) + 207 MB (downloads) + 47 MB (fonte) | Baixa o .NET SDK 8.0.425 sozinho, com hash fixo. O tradutor leva 8,5 s |
| Configurar o runtime sem o jogo | 27,9 s | | Baixa as dependências do Aurora |
| Compilar runtime, Aurora e testes, `-j5` | 98 s | 254 MB | O consumo foi de cerca de 1 GB: a RAM livre caiu de 3850 para 2849 MiB |
| 67 testes, 5 em paralelo | 94 s | | Dois testes de JIT dominam |
| SDK do PS5 + RADV (release), 5 jobs | cerca de 5 min | 1,4 GB (`ref/PS5_Vulkan/.deps`) | Mesa: mais 497 MB do clone raso |

Use no máximo `-j5` nesta máquina enquanto houver outros programas abertos. O padrão do upstream é 4 jobs (`-DJOBS`).

## 3. Build e testes no PC sem o jogo

```sh
cd <raiz>/EmissaryRecomp
cmake -G Ninja -S wiicompiled/runtime -B build/pc-tests \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DMKW_BUILD_PRODUCTS=OFF -DMKW_FLAT_MEMORY=OFF -DMKW_LEAN_MEMORY=ON \
  -DMKW_BUILD_INTERPRETER_TESTS=ON -DMKW_BUILD_PSQ_TESTS=ON
ninja -C build/pc-tests -j5 -k 0
ninja -C build/pc-tests mkw_cr_logical_tests mkw_cr_field_tests \
  mkw_module_function_match_tests mkw_host_fma_tests mkw_det_clock_tests
prlimit --core=1 ctest --test-dir build/pc-tests -j5 --timeout 120
```

O `prlimit` evita que o aborto conhecido do `mkw_save_states_tests` vire um aviso de programa fechado, com som, na área de trabalho da pessoa.

O segundo `ninja` é necessário: o CMake marca esses cinco testes como `EXCLUDE_FROM_ALL`, e sem ele o `ctest` os dá como falha.

### Linha de base dos testes

Com o upstream intocado: **61 de 67 passam**. As 6 falhas são do upstream, não da máquina. Uma mudança nossa não pode aumentar esta lista.

| Teste | Resultado | Causa |
|---|---|---|
| `mkw_psq_helpers_tests`, `mkw_psq_scalar_store_tests`, `mkw_psq_scalar_store_lean_tests`, `mkw_psq_reserved_tests` | Não compilam | O header falso `tests/psq_memory/ppc_isa_memory.h` não tem `LeanLoadUnmapped` nem `kLeanZeroRange`, que o header real ganhou |
| `mkw_guest_memory_map_tests` | Falha 1 verificação | O teste espera ler a MEM1 pelos endereços físicos `0x01C00010` e afins no caminho rápido. O runtime agora devolve 0 para endereço que nenhum BAT mapeia. As 8 vistas de `0x8...` e `0xC...` leem certo |
| `mkw_save_states_tests` | Aborta | O `Memory::GetPointer` falso do teste aborta num endereço que ele não conhece. A chamada exata não foi investigada |

`mkw_jit_forms_tests` leva cerca de 50 s sozinho e passa de 60 s com outros testes em paralelo. Por isso o `--timeout 120`. No PS5 o JIT fica desligado.

## 4. Build do jogo no PC

Precisa de um dump próprio do Brawl USA (RSBE01, revisão 1 ou 2). O runtime lê `.iso`, `.ciso`, `.wbfs`, `.rvz`, `.wia` e `.gcz` direto, então não é preciso extrair nem instalar o Dolphin.

```sh
cmake -DDISC=/caminho/do/brawl.rvz -DJOBS=4 -P build.cmake
```

Não é preciso instalar o .NET no sistema. `ccache` não está instalado; ajuda nas recompilações.

Medido em 2026-12-28, vanilla, revisão 2, 4 jobs, com a memória do build limitada a 7 GB:

| Passo | Tempo | Pico de RAM | Observação |
|---|---:|---:|---|
| Do disco ao fim da tradução | 67 s | | |
| Até o link, na primeira vez | 320 s | 5152 MiB | 968 de 970 passos; o link falhava (abaixo) |
| Retraduzir, compilar 2 objetos e ligar | 116 s | 4939 MiB | Usou o limite de 1 GiB de swap, sem faltar memória |

O executável `build/native/WiiCompiled` tem 228 MB, com os símbolos. O que vai para a memória: `.text` 139,1 MB, `.rodata` 30,1 MB, `.eh_frame` 8,8 MB, `.data` 3,6 MB e `.bss` 15,0 MB, perto de 197 MB.

Para jogar:

```sh
cd <raiz>/EmissaryRecomp/build/native
env -u VK_DRIVER_FILES -u VK_LOADER_LAYERS_ENABLE -u VK_ADD_LAYER_PATH ./WiiCompiled
```

O shell desta máquina pode trazer essas três variáveis de outro projeto; com elas, o jogo para em `SDL_HINT_GPU_DRIVER vulkan unsupported!`. Medido em 2026-12-28: 60 fps numa luta (média de 16,71 ms por frame, pior frame 69,4 ms) e pico de 470 MB de RAM.

Arquivos de save que faltam no primeiro uso (`autosv0.bin`, `banner.bin`, `collect.vff`) e `startup/smash_ball.png` aparecem como falha no log do boot. São normais.

Testes automáticos usam uma pasta de usuário separada (`build/qa-pc`), nunca a `build/native/UserData`, que é da pessoa. O processo não pode ser fechado sem ver se ela está jogando.

### Replay com checksum por frame

`ps5/tests/replay.sh` joga sozinho uma luta de 2 minutos (Mario contra CPU, do boot à tela de resultado) com o relógio virtual do runtime e grava, a cada retrace, os hashes da MEM1, da MEM2 e do estado do jogo.

```sh
mkdir -p <raiz>/EmissaryRecomp/build/replay && cd <raiz>/EmissaryRecomp/build/replay
../../ps5/tests/replay.sh ../native/WiiCompiled /caminho/do/brawl.rvz saida.hashes   # a pasta saida.d não pode existir
../../ps5/tests/replay-cmp.py ref.hashes saida.hashes
```

Medido em 2026-12-29: três execuções iguais em todas as colunas, em 9838 retraces, uma delas com a CPU ocupada por outros processos. Um botão a mais no meio da luta muda o hash no frame seguinte. Cada execução leva cerca de 166 s.

- A referência é `build/replay/ref.hashes`, fora do git (SHA-256 `9cacdd162a950f4adb77649cd149fd6cd9df15852c5c13d38f06c92b731dccd4`). Vale para o executável daquele dia; refaça se ele for recompilado.
- **128 bytes da MEM1 ficam fora do hash** (`804951c0-80495240`): duas cópias de EFB de 4x4 pixels, do tipo que o runtime descreve como sonda do brilho da lente (`gx_copy.cpp:378`). A GPU as devolve de forma assíncrona. Sem a exclusão, só a MEM1 difere, em 31 retraces, e volta a ficar igual. Um watchpoint num trecho da luta não viu o jogo ler dali; não cobriu a luta inteira.
- **O número de série do Wii vem do relógio do host** quando a NAND é criada (`nand_settings.h`, `GenerateSerial`) e aparece na MEM1. O script grava um `setting.txt` fixo.
- Uma NAND nova precisa da pasta `wii_bootstrap` ao lado do executável.

**No PS5, 2026-12-29:** o mesmo roteiro no console dá o mesmo checksum do jogo, a mesma MEM2 e o mesmo relógio que o PC nos 9838 retraces, em duas rodadas iguais entre si.

- A MEM1 difere a partir do retrace 4542 (`scMelee`) e não volta a ficar igual. No retrace 4542 são 101 pixels entre `816f6a84` e `816f8739`, lidos como RGB565, quase todos com diferença de um nível em um canal. Parece uma cópia de EFB que cada GPU arredonda do seu jeito (Arc B580 no PC, RADV no console). A cópia não foi identificada no código.
- **Falta provar que essa é a única diferença:** repetir com a faixa em `NSMBW_DET_HASH_SKIP` nos dois lados. Fazer antes do rollback entre PS5 e PC (Fase 6).
- `NSMBW_LOG_FPS`, `BRAWL_PAD_SCRIPT` e as demais entram pelo `env.txt`. A `userdata` da pessoa foi trocada por uma nova durante o teste.

### Save entre mods

`ps5/tests/save_mods.sh` joga uma luta num build, grava o save e guarda o NAND, para abrir em outro build. Resultados e custo de cada mod em `planos/5.4-gestor-de-mods.md`.

### Recompilar

- No PC, qualquer mudança em `wiicompiled/runtime/src` faz o jogo ser traduzido de novo. No build do PS5, não (seção 5).
- O upstream não ligava sem o core do Brawl Online, que é o padrão (`--brawl-online=off`): 42 símbolos indefinidos, com GNU ld e com lld. Corrigido em `brawl_online_core.cpp`, com respostas vazias quando `MKW_BRAWL_ONLINE_CORE` não existe. O build com o core só passou por checagem de sintaxe.

### Project+ 3.2.1 no PC

Pacote `Project+.v3.2.1.Wii.Lite.zip` do GitHub do projeto, 1.561.917.280 bytes, SHA-256 `1691cc998b1244604e9ff3b0d82ac07111d6e388ffcc618e58d788b7be5012df`. Só a pasta `Project+` de dentro dele é usada, em `<raiz>/ref/pplus/`, fora do git, como a spec e os dumps.

O cartão é montado uma vez e reaproveitado: montá-lo grava a hora atual nas entradas, que chega à memória do jogo. Sem isto, duas rodadas iguais divergem no checksum do jogo na seleção de personagem.

```sh
cd <raiz>/ref/pplus            # extract/Project+ já extraído
mkdir -p seed/SD runs && cp -a extract/Project+ seed/SD/
cd runs
run() {  # run <nome> <roteiro> <executável>
  REPLAY_USERDATA=$PWD/../seed REPLAY_SCRIPT="$2" BRAWL_UNTHROTTLED=1 \
    <raiz>/EmissaryRecomp/ps5/tests/replay.sh "$3" <disco.rvz> "$1.hashes"
}
run mk '0:IDLE:1000000;30:EXIT' <executável> && cp -a mk.d/UserData/Cache ../seed/
```

Roteiro da luta (Mario contra CPU aleatória, estágio aleatório, 60 s; o P+ abre direto na seleção de personagem):

```sh
roteiro="0:IDLE:1000000;scStrap*120:A;scBoot*60:A"
roteiro+=";scSelctCharacter+200:SRIGHT:15;scSelctCharacter+240:A;scSelctCharacter+340:SLEFT:15;scSelctCharacter+360:SUP:32"
roteiro+=";scSelctCharacter+420:A;scSelctCharacter+540:START;scSelStage+120:A"
roteiro+=";scMelee*211:SRIGHT:50;scMelee*307:SLEFT:50;scMelee*37:A;scMelee*131:B;scMelee*173:X:12"
roteiro+=";scMelee*263:SDOWN+B;scMelee*199:SRIGHT+A;scMelee*149:R:20;scMelee*331:Z"
roteiro+=";scMelee+900:SHOT;scMelee+2000:SHOT;scMelee+3400:SHOT;scMelee+3700:EXIT"
```

`BRAWL_JIT=0` desliga o JIT, e `BRAWL_PATCH_STATS=<arquivo>` grava uma linha por quadro (a 1ª coluna são chamadas a variants, a 2ª chamadas ao interpretador, a 8ª instruções interpretadas).

A spec sai de uma rodada dessa luta com os dumps do primeiro quadro de `scMelee`; o `<wiicompiled>` é o de uma tradução já feita, `<build>/source/wiicompiled`:

```sh
mkdir -p ../spec
BRAWL_DUMP_ON_SCENE="scMelee:80001800-80003000,80550000-80566000,80566000-80580000,80004000-80406500,80673F00-80B85000,81050000-81070000:$PWD/../spec/dump" \
  run cap "$roteiro" <executável>
python3 <raiz>/EmissaryRecomp/wiicompiled/projects/brawl/tools/gen_variant_spec.py <wiicompiled> \
  $PWD/../spec/dump $PWD/../spec/out --patched-log $PWD/cap.log
cd <raiz>/EmissaryRecomp && DOTNET_gcServer=0 DOTNET_gcConcurrent=0 cmake -DDISC=<disco.rvz> -DJOBS=3 -DBUILD_DIR=$PWD/build/pc-game-pplus \
  -DCODE_VARIANTS=<raiz>/ref/pplus/spec/out/spec.txt -P build.cmake
```

Medido em 2026-12-29: 1190 variants traduzidas e 20 deixadas ao interpretador; 524 s com 3 jobs, pico de 5,95 GB no cgroup; `.text` de 139,1 para 148,2 MB e `.rodata` de 30,1 para 31,3 MB. Na luta, por quadro (média dos últimos 3400):

| Build | Instruções interpretadas | Chamadas ao interpretador | `game` ms |
|---|---:|---:|---:|
| sem spec, com JIT | 201,8 mil | 1518 | 7,15 |
| sem spec, `BRAWL_JIT=0` | 201,8 mil | 1518 | 6,98 |
| com spec, `BRAWL_JIT=0` | 8,6 mil | 19 | 6,22 |

Os três deram os mesmos hashes nas quatro colunas em 4983 retraces. O tempo é de uma rodada só de cada, sem limite de quadros, com o PC em uso. Sem mod no cartão, o build com a spec repetiu a MEM2 e o checksum do jogo do replay vanilla nas duas rodadas. A MEM1 foi igual numa e diferiu num único retrace na outra (9494, `scVsResult`), sem se repetir com dump.

### Custo do rollback (tarefa 6.4)

`ps5/tests/rollback_cost.py` gera o arquivo de controles do teste de esforço (`gerar <arquivo>`: porta 1 humana, semente 1, 1200 quadros) e resume o CSV (`resumir <trace.csv>...`, que lê também o `<trace.csv>.snapshots.csv`).

- **Distância `d` são `d - 1` quadros refeitos mais o mostrado** (`stress_session.cpp`, `HandleRollback`): 7 avanços a distância 7. Um rollback de 7 quadros em rede seriam 8.
- **Sem `NSMBW_DET_HASH` para medir tempo.** Ele faz o hash da MEM1 e da MEM2 a cada retrace, dentro do avanço: o quadro refeito passa de 1,3 para 7,0 ms neste PC. O `replay.sh` o liga por padrão; `NSMBW_DET_HASH=` (vazio) desliga. Os tempos de `game` da tabela do P+ acima saíram pelo `replay.sh`, com o hash ligado; não foram refeitos.
- O relógio do roteiro anda a cada avanço, refeito ou não: o `EXIT` precisa de folga (a distância 7 são 4152 avanços).

No PC, cada rodada é o `run` do P+ com `NSMBW_DET_HASH= BRAWL_JIT=0 BRAWL_ROLLBACK_INPUT=<arquivo> BRAWL_ROLLBACK_DISTANCE=<d> BRAWL_ROLLBACK_TRACE=<csv>` e o roteiro abaixo.

**No PS5**, com o executável instalado (`PPSA99412`) e o P+ já em `/app0/userdata`:

1. No PC: `ps5/tests/rollback_cost.py gerar controles.brpad` e envie para `/data/homebrew/PPSA99412/userdata/controles.brpad`.
2. `/app0/env.txt` só com estas linhas (guarde o anterior), trocando `d7` e o `7` por cada distância (0, 4, 7), uma rodada por lançamento:

```
NSMBW_DETERMINISTIC=1
BRAWL_UNTHROTTLED=1
BRAWL_JIT=0
BRAWL_ROLLBACK_INPUT=/app0/userdata/controles.brpad
BRAWL_ROLLBACK_DISTANCE=7
BRAWL_ROLLBACK_FRAMES=600
BRAWL_ROLLBACK_TRACE=/app0/userdata/rb-d7.csv
BRAWL_PAD_SCRIPT=0:IDLE:1000000;scStrap*120:A;scBoot*60:A;scSelctCharacter+200:SRIGHT:15;scSelctCharacter+240:A;scSelctCharacter+340:SLEFT:15;scSelctCharacter+360:SUP:32;scSelctCharacter+420:A;scSelctCharacter+540:START;scSelStage+120:A;scMelee+6000:EXIT
```

   `BRAWL_JIT=0` mede o interpretador. Sem essa linha mede-se o JIT, que é o padrão desde 2026-12-29.
3. O título fecha sozinho no `EXIT`. Baixe `rb-d7.csv`, `rb-d7.csv.snapshots.csv` e `logs/emissary.log` antes da rodada seguinte.
4. No `emissary.log`, confira: `env.txt: BRAWL_ROLLBACK_DISTANCE=7`; nenhum `env.txt: ... was ignored`; `[rollback] /app0/userdata/controles.brpad input, limit 1200`; `[rollback] N ranges, B bytes, distance 7` (no PC, com o P+: 125 e 59961524); `[rollback] COMPLETE frames=600 ... advances=4152 desyncs=0` (distância 4: 2385; 0: 600); `[snapshot] mode=dirty-delta`.
5. `ps5/tests/rollback_cost.py resumir rb-d0.csv rb-d4.csv rb-d7.csv`. O número que decide é o p99 da linha `ATUALIZAÇÃO`.

Se não houver `COMPLETE` e o log chegar ao `EXIT`, o roteiro acabou antes: aumente o `scMelee+6000`.

## 5. Build para PS5

### Revisões usadas

| Repositório (em `<raiz>/ref/`) | Commit |
|---|---|
| `PS5_Vulkan` | `7f492b4c6f67a4e8c8c67a4272cfeef22abea9cc` |
| `PS5_Mesa` | `1ba9874f478657ccf6da72ce55f0260164cc0bd0` |
| `PS5_PayloadSDK` (fork Mihawk), para o RADV, pelo PS5_Vulkan | `b83202be73e930050e00de0f1b4d9ec46c0391bf` |
| `PS5_PayloadSDK` (fork Mihawk), para os títulos, em `ref/toolchain/ps5-payload-sdk` | `88d6e41ec7ee7e76d871ff14cd78b5cc4c8e5989` |
| `PS5_VulkanTemplate` | `91179df760df1e6c6f2d4d172bc435319d79ff3c` |

Os quatro ficam lado a lado, porque os scripts procuram os vizinhos por caminho relativo.

### Passos

```sh
ps5/tools/setup.sh            # monta ../ref; outra pasta como argumento, JOBS=n para limitar (padrão 5)
```

São dois SDKs. O do RADV é antigo para o port: não tem `ps5_vrange_commit` nem `ps5_localeconv` e não zera a memória direta que entrega. O PS5_WindWakerHD faz o mesmo, com o RADV num SDK e o título em outro mais novo.

O script baixa as revisões da tabela (menos o PS5_VulkanTemplate), o zlib e o `compiler-rt`, confere os hashes e gera o SDK, o `libc.prx`, o `ps5-native-tool` e o RADV release. Ao final, imprime as variáveis para o build de um título. O que já está na revisão certa não é refeito.

Medido em 2026-12-30, com a versão final, em pasta vazia e com 5 jobs: 2 min 6 s e 2,1 GB; rodar de novo leva menos de 1 s. Fora da pasta, ele só usa uma pasta temporária, que apaga, e o `~/.wget-hsts` do `wget`. O `libc.prx` saiu com o SHA-256 que o PS5_Vulkan documenta (`e6ff45d1...a0036`).

Depois do `setup.sh`, para compilar o runtime, o Aurora, o SDL3 e os testes do runtime:

```sh
ps5/tools/build.sh            # sai em build/ps5; JOBS=n para limitar (padrão 5)
```

Cada teste vira um título em `build/ps5/<teste>.title/PPSA99413`, já aprovado pelo `check-elf.sh`. A pasta completa ocupa 6,8 GB.

- `build/ps5/emissary.title/PPSA99412` é a cola do título sem o jogo: mostra as pastas, a memória e as operações de arquivo.
- O triângulo por SDL_GPU é à parte: `ps5/tests/gpu_triangle.sh` monta o título em `build/gpu_triangle`; com `--host`, roda no PC.
- Todos usam o mesmo ID, então vai um por vez ao console.
- Os links são feitos um por vez, porque o `radv-link.sh` grava um temporário de nome fixo em `ref/PS5_Vulkan/build`. Não ligue títulos em duas worktrees ao mesmo tempo.
- O Clang para PS5 escreve os construtores em `.ctors`, na ordem inversa da que o CRT percorre. O `ps5/tools/cc-init-array.sh` corrige isso em toda compilação.
- Símbolo fraco sem provedor precisa de `-z nodynamic-undefined-weak`: o conversor recusa qualquer import que nenhum módulo exporta. O `link-title.sh` já passa a opção.

Para o jogo, a partir da imagem do disco:

```sh
ps5/tools/build-game.sh "<disco.rvz>"    # título em build/ps5-game/native/WiiCompiled.title/PPSA99412
```

Traduz em `build/ps5-game/translate` e compila em `build/ps5-game/native`. Medido em 2026-12-29, 4 jobs: 616 s do zero, pico de 5,0 GB de RAM; só religar, 80 s.

- `.text` tem 161,4 MB e `.rodata`, 45,1 MB. A imagem na memória ocupa 246,8 MiB, e o `eboot.bin`, 245 MB.
- O tradutor em .NET com GC de servidor estoura a RAM do PC. O script usa `DOTNET_gcServer=0`, `DOTNET_gcConcurrent=0` e `DOTNET_GCConserveMemory=9`.
- O script só traduz de novo quando muda o disco, o tradutor, o projeto, `tools/build.py` ou o que o tradutor lê de `runtime/src` (`ps5/tools/translate.py`): registros de funções nativas, `MKW_NATIVE_BODY`, declarações `func_X_eabi` e a assinatura e o corpo das funções registradas. Mexer no corpo de uma função registrada traduz de novo, mesmo sem mudar o registro. Com a tradução em dia, o `dotnet` não é iniciado.
- Se `wiicompiled/translator/src` mudar (upstream), qualquer mudança em `runtime/src` volta a traduzir. `ps5/tools/test-translate.py` falha e mostra o hash novo, a gravar depois de conferir o que o tradutor lê.
- Neste PC, a pasta de build em uso é `wt-4.8-traducao/build/ps5-game`, na raiz de trabalho: passe-a como `OUT_DIR`, de qualquer worktree. Do zero, sem traduzir, são 481 s. A tradução inteira precisa de cerca de 5 GB livres.
- O título compila o `ps5/` de uma cópia em `OUT_DIR/port`. Outra worktree pode compilar na mesma pasta, sem recompilar o que não mudou. Precisa de `rsync`.
- O `ninja` não religa quando só mudam os scripts de link ou os shims. Apague o alvo `WiiCompiled` antes.
- Os símbolos para resolver o endereço de uma falha ficam em `WiiCompiled.title/link/title.elf`.

Para o título de teste do RADV:

```sh
cd <raiz>/ref/PS5_Vulkan
export PS5_CLANG=<raiz>/ref/toolchain/ps5-clang   # ver a armadilha abaixo
RADV_ARCHIVE=$PWD/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a \
  bash tools/build-radv-title.sh        # dist/PPSA99014
```

### Armadilha 1: AVX-512 vindo do `compiler-rt` do sistema

O primeiro título morreu antes do `main`, com SIGILL ("privileged instruction fault") em `__cpu_indicator_init`, numa instrução `vmovdqa64 ..., %zmm1`.

O `radv-link.sh` liga o `libclang_rt.builtins-x86_64.a` do PC. No CachyOS esse pacote é compilado para x86-64-v4, com AVX-512. O Zen 2 do PS5 não tem AVX-512.

Correção: usar o `compiler-rt` do repositório oficial do Arch (x86-64 básico). O `setup.sh` baixa o pacote e escreve o `ref/toolchain/ps5-clang`, que responde a `--print-resource-dir` com a pasta dessa biblioteca e repassa o resto ao clang do sistema.

- Pacote: `compiler-rt-23.1.7-2-x86_64.pkg.tar.zst`, assinatura conferida com `pacman-key --verify`.
- `libclang_rt.builtins-x86_64.a`: SHA-256 `913a97621a6d697b30094eb51d6c7ef4dbe99a2b68d4cfd873a797460e8f4b9e`.
- Ao atualizar o clang, troque o pacote pela mesma versão (URL e hash no `setup.sh`).

**Regra:** todo ELF do port passa por esta verificação antes de ir ao console. Só as funções `blake3_*_avx512` podem aparecer; o Mesa as escolhe em tempo de execução pelo `cpuid`.

```sh
ps5/tools/check-elf.sh <build>/link/llvm-pie.elf
```

Passe o ELF ligado, com símbolos: no título do jogo é `WiiCompiled.title/link/title.elf`. O `eboot.elf` convertido não tem símbolos, então o script não reconhece o BLAKE3 e reprova.

O script procura o prefixo EVEX (byte `62`), não o texto `%zmm`. Na biblioteca do CachyOS, `__negsf2`, `__fixsfdi` e outras usam EVEX só com registradores `%xmm`, e a busca por `%zmm` não as via. Teste: `ps5/tools/test-check-elf.sh`.

### Armadilha 2: `zlib.net` pode não responder

Nesta rede o endereço não resolve e o setup do PS5_Vulkan para no zlib. O `setup.sh` baixa antes o mesmo arquivo do GitHub; o script deles confere o hash e o aceita.

### Armadilha 3: `new-title.py` faz commit

O gerador do PS5_VulkanTemplate termina com um `git commit` e falha sem identidade do git. Os arquivos já estão completos nesse ponto.

### Armadilha 4: `SDL_getenv` não vê o `env.txt`

No console `SDL_getenv` devolve `NULL` para tudo que o título definiu com `setenv`. O SDL copia o ambiente de `dlsym(RTLD_DEFAULT, "environ")`, que no título estático devolve 0 (medido em 2026-12-29). Use `SDL_getenv_unsafe`, que chama o `getenv` da libc. `SDL_GetHint` passa pelo mesmo lugar: um hint do SDL no `env.txt` não tem efeito, só `SDL_SetHint` no código.

## 6. Levar ao console

1. Envie a pasta do título para `/data/homebrew/<TITLE_ID>` (MCP do ps5upload, `upload_dir`).
2. Registre com `games_register` na primeira vez. O FTP não é necessário.
3. Capture o klog na porta 3232 **antes** de lançar. Se a porta estiver fechada (o `klogsrv` não está no autoload), leia `GET /api/ps5/syslog/tail` do ps5upload em intervalos curtos: traz as linhas do kernel e dos títulos.
4. Lance com `games_launch`. Um erro no retorno não prova que o título não subiu: uma vez veio `launch_sony_error_0x80940033` e o título rodou. Decida pelo klog.

### O que um agente pode mudar no console

Pedido da pessoa responsável em 2026-12-29, quando desligou as confirmações do ps5upload. Só o `qa` mexe no console.

- **Apagar: nunca**, nem o que é nosso. O que sobrar de um teste é renomeado e listado no relatório; quem apaga é a pessoa, ou um agente com autorização dela para aquele arquivo.
- **Escrever, regravar e renomear: só dentro de `/data/homebrew/PPSA99412` e `/data/homebrew/PPSA99413`.** Antes de regravar, cópia no PC conferida por sha256.
- **`userdata` da pessoa** (save, mods, configuração): só renomear a pasta inteira e devolver, nunca escrever nela. Durante o teste ela se chama `userdata.pessoa-<tarefa>`: só `userdata` e nomes que começam com `userdata.pessoa` são protegidos. O teste prepara os arquivos dele em `userdata.teste-<tarefa>` e só então troca as pastas; depois da troca, o `userdata` do teste também não aceita escrita.
- **Cópia e conferência: só o save e a configuração.** Antes do teste, copiar `NAND/`, `Config.toml`, `Cheats/`, `keyboard_bindings.dat` e os `*.controller`; no fim, conferir esses por sha256. **Não copiar, baixar nem conferir os mods** (`SD/`, `mods/`, `texture_replacements/` e o `sd_card.raw`), nem o resto de `Cache/` e os logs: a pessoa responsável disse em 2026-12-30 que os mods não mudam até o fim do desenvolvimento. Não apagar nem escrever neles continua valendo.
- **Mudança só pelas ferramentas MCP do ps5upload.** `curl` ou script contra o motor (porta 19113) ou contra o console serve só para ler: nada de POST, FTP ou envio ao carregador de ELF. A trava não vê o Bash.
- **Fechar: só os nossos dois títulos.** Outro jogo ou aplicativo aberto é motivo para parar e avisar.
- **Nunca:** desligar, reiniciar ou suspender o console, restaurar ou apagar save do sistema, desinstalar ou desregistrar título, limpar disco, matar processo, rodar comando no console, mudar o autoload ou os payloads.
- O relatório lista cada escrita, renomeação e fechamento, com o caminho.

Quem impõe isso é `.claude/hooks/trava-do-console.py`, desde que esteja ligado no `.claude/settings.json` da raiz de trabalho. Só a pessoa liga ou desliga. **Sem a trava ligada, nenhum agente usa o console:** antes de cada rodada, conferir que o item `mcp__ps5upload__.*` está no arquivo. Com ela, a leitura passa, a escrita passa só nas nossas pastas, e o resto pergunta à pessoa ou é negado. Uma negação é para parar e relatar, não para tentar por outro caminho.

### Copiar arquivos do console

- **O download de um arquivo muito grande pode vir corrompido.** Em 2026-12-29, o `sd_card.raw` (8,5 GB) baixado por `GET /api/ps5/fs/get`, num pedido só, veio com 1790 bytes errados, nos últimos 16 bytes de blocos de 256 KiB, e com um hash diferente a cada download. O arquivo no console estava certo. Os outros 11.143 arquivos do `userdata`, pela mesma rota, vieram certos. A causa não foi investigada.
- **Conferir cópia grande pelo BLAKE3:** `files_hash` calcula no console, e o resultado se compara com o BLAKE3 da cópia local. Sem `b3sum` no PC, a `libLLVM` tem as funções `llvm_blake3_*`, que se chamam por `ctypes`.
- **Arquivo muito grande se baixa por `files_download`** (MCP do ps5upload). Na rodada da 6.7i, o `sd_card.raw` veio corrompido de novo por `fs/get` e certo por `files_download`.
- O `sd_card.raw` muda quando a pessoa joga. O atual está em `ref/mods/backup-console-2026-12-29g/` (BLAKE3 `9f783f41…211c`, igual ao do console). O de `-29e/` é o anterior (`6a16a81d…dad2e8`), e o de `-29f/` está corrompido: não usar.
- **Esperar o envio terminar antes de renomear a pasta de destino** (`upload_file` e depois `jobs_wait`). Em 2026-12-29, renomear logo após o envio deixou uma pasta a mais com o nome antigo.

### Ler o klog

- As linhas do título começam com `[emissary] `. A última é `main returned <status>`.
- `printf` do console não passa pelo `stdout` do SDK: trocar o `stdout` não o leva ao klog. O `link-title.sh` desvia as funções de escrita para o `ps5/src/console.c`, que escreve no klog na hora. O `write` nos descritores 1 e 2 também vai para lá. Ficam de fora `fputws` e `fwprintf`.
- **O klog não tem tudo.** Depois do boot, uma thread grava o log a cada 500 ms: o lote inteiro no arquivo e só os primeiros 4 KiB no klog, porque cada byte ali custa cerca de 43 µs (`precedentes.md`, seção 2.11). Para analisar uma rodada, use o `emissary.log`. A linha `log: N lines lost` diz que o buffer encheu.
- `exit status <n>` é a saída pedida pelo jogo; `App Crash` e `exited on signal` são falhas. Uma queda sem passar pelo tratador perde até meio segundo de log.
- As mesmas linhas ficam em `/app0/userdata/logs/emissary.log`; as da execução anterior, em `emissary.previous.log`.
- São normais no fechamento: `Kill for LoadExec`, `Exit spawn failed : 0x80aa001a ELF path=exit` e `CRASH KILL_END`. Sozinhos, não indicam crash.

### Travamento em 2026-12-29

Às 00:35 o console parou de responder e reiniciou, no 16º lançamento seguido do `PPSA99413` em cerca de 4 minutos, com o Moonlight conectado. O teste tinha terminado bem (`main returned 0`). As últimas linhas do klog são do sistema: `SceVideoRecSrv ... OnAppLaunchEnd is running for 40004 msec` e `CheckExecAppTimeout ... Force state to 'STOP'`. Não há linha de kernel panic, e a causa não foi provada. A suspeita é a soma de lançamentos rápidos com a captura de tela do ProsperoSunshine.

**Repetiu-se às 17:36 do mesmo dia**, com uma sequência mais completa, no 5º lançamento em 12 minutos (`wt-6.7-velocidade/build/qa-6.7c/queda/`):

| Hora | O quê |
|---|---|
| 17:21 | ProsperoSunshine fechado; já não estava aberto durante os lançamentos |
| 17:31:22 e 17:31:32 | Um título fecha e o seguinte é lançado 10 s depois, contra a regra dos 20 s. Os dois lançamentos seguintes esperaram 30 s |
| 17:33:52 | 5º lançamento. O pedido volta com `The operation timed out.`, mas o jogo sobe e roda até o fim |
| 17:34:02 | `EventCallback(PPSA99412, SCE_LNC_EVENT_APP_LAUNCH_END) has been blocked`, com `SceVideoRecSrv ... OnAppLaunchEnd is running` |
| 17:36:02 | 125 s de bloqueio: `Timed out. Force Abort`, e o `SceShellCore` aborta |
| 17:36:16 | O console some da rede e inicia do zero, sem o jailbreak |

- **Provado:** o serviço de gravação de vídeo do sistema prendeu o evento de lançamento, e o `SceShellCore` abortou por isso. Nas duas vezes o jogo ou o teste tinha terminado bem.
- **Não provado:** que o aborto derrube o console, e o que prende o serviço. O intervalo de 20 s não bastou, e o Sunshine aberto não é necessário no momento, embora tenha rodado nas duas sessões.
- **Regra nova:** no máximo 3 lançamentos por sessão de console, com pelo menos 60 s entre um fechamento e o próximo. Depois de cada lançamento, ler o syslog por 30 s: se aparecer `has been blocked` ou `OnAppLaunchEnd is running`, não lançar mais nada, baixar os registros e avisar a pessoa, porque restam cerca de 2 minutos.

### Medir a velocidade no console

Tudo entra pelo `/app0/env.txt` e fica desligado sem a variável:

| Variável | O que faz |
|---|---|
| `BRAWL_SAMPLE=1000` | Uma amostra da thread do jogo a cada 1000 µs, só nos quadros refeitos, em `/app0/userdata/samples.txt`. Custa 1,5% do quadro refeito. O arquivo é regravado a cada execução |
| `BRAWL_AFFINITY_GAME=2` | CPUs da thread do jogo |
| `BRAWL_AFFINITY_GX=4` | CPUs da thread do GX |
| `BRAWL_AFFINITY_OTHER=0,1,6-12` | CPUs das outras. O log traz a máscara pedida e a obtida; `NOT AS ASKED` diz que foi recusada |

- Resumo da amostra: `ps5/tools/symbolise-samples.py samples.txt title.elf`, com o `title.elf` do mesmo `eboot.bin`. Guarde os dois juntos.
- `ps5/tools/test-profile.py title.elf` confere os dois instrumentos no PC.
- Medidas da máquina, sem o jogo: `ps5/tests/machine_probe.sh` gera um título (`PPSA99413`, 20 s); com `--host`, roda no PC.
- O `cc` do `link-title.sh` não passa pelo `cc-init-array.sh`: um `__attribute__((constructor))` num `.c` compilado ali não roda.

### Ver a tela no PC

O console transmite pelo ProsperoSunshine 1.0.0-rc.5 (`PPSA47989`, GPL-3.0) e o PC recebe pelo Moonlight 6.2.0. Os dois estão instalados e pareados desde 2026-12-28, a pedido da pessoa responsável. O Remote Play oficial recusa a sessão neste console (`80108b12`).

```sh
# o espaço antes de PS5 faz parte do nome
~/.local/bin/Moonlight-6.2.0-x86_64.AppImage stream 192.168.3.110 " PS5 Screen" --1080 --fps 60 --display-mode windowed --no-performance-overlay --no-quit-after
```

- Depois de reiniciar o console, envie `~/.local/share/prosperosunshine/prospero_sunshine.elf` ao carregador de ELF (`payloads_send`, porta 9021). Não está no autoload.
- Ao abrir e ao fechar um título, a imagem para por cerca de 2 s. Um título que fecha em poucos segundos não aparece.
- Os testes deram os mesmos tempos com e sem o Moonlight aberto. O custo para a GPU e a memória não foi medido: nas medidas de desempenho, desligue o servidor.
- Capture só a janela do Moonlight, nunca a tela inteira nem a janela ativa, que podem mostrar conteúdo particular da pessoa. Com o ImageMagick, use `import -silent -window <id>`: sem o `-silent`, cada captura apita no PC.
