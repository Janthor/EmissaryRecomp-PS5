# Portão gráfico: triângulo Vulkan no FW 14.42

Executado em 2026-12-28 num PS5 com firmware 14.42, kstuff e ShadowMountPlus ativos.

**Resultado: passou.** O RADV roda como título instalado, desenha e apresenta a 59,9 fps. A prova é o quadro gravado pelo próprio título, o log e a confirmação de quem viu o triângulo na TV.

![Quadro gravado pelo título](img/gpu-gate-triangulo.png)

## 1. Teste do RADV (`PPSA99014`, do PS5_Vulkan)

153 verificações passaram e 1 falhou.

| Item | Resultado |
|---|---|
| Dispositivo | `PlayStation 5 GPU (RADV NAVI21)`, Vulkan 1.4.354, Mesa 26.2.0 |
| Triângulo | Lido de volta e conferido texel por texel |
| Apresentação | 60 quadros em 3840×2160, FIFO, 59,940 Hz, por `VK_KHR_display` |
| Coerência de memória | CPU e GPU enxergam as escritas uma da outra sem flush |
| MXCSR | 0x1f80 no `main` e nas threads novas |
| Cache de shaders | Gravado em `/app0/radv-shader-cache` |
| `sceKernelMprotect` com acesso da GPU | Aceito |

**A falha:** `display: its modes`. O teste pede os modos do display com espaço para 2, e a chamada não devolve `VK_SUCCESS`. A causa provável é `VK_INCOMPLETE`, por este console oferecer mais de 2 modos; não foi provada. Não impede a apresentação. O nosso driver de vídeo deve perguntar a quantidade antes de ler a lista.

O processo termina com SIGSYS no `exit()`, que o PS5_Vulkan documenta como conhecido.

## 2. Triângulo (`PPSA99161`)

Título descartável criado com o PS5_VulkanTemplate, usando o `examples/triangle` original.

```
[Triangle] sample triangle: ok, 900 frames in 15.85 s, 59.9 fps after the first half
[Triangle] samples: 1 ok, 0 failed
[Triangle] ends: status 0
```

Sem registro de crash. A captura é de 1920×1080; a imagem acima foi reduzida.

## 3. O que isto prova no 14.42

- O `libc.prx` gerado a partir de fonte aberta funciona. Não é preciso nenhum arquivo da Sony.
- O clang 23 compila e liga o RADV.
- `/app0` é gravável pelo título, sem pedir privilégio extra.
- Enviar e registrar pelo ps5upload basta, sem FTP e sem mexer no autoload.

## 4. O que não prova

- **SDL_GPU sobre este RADV.** É o próximo risco gráfico: o SDL recusa driver sem versão de conformidade, e o patch que aceita só vale para o Switch (`aurora-main/cmake/AuroraSDL3Patches.cmake:210-222`).
- Memória do guest, fibras, áudio, controle e rede.
- Estabilidade longa: o teste maior durou 16 segundos.
- Desempenho com a carga do Brawl.
- Suspender, retomar e botão PS.

## 5. Primeira tentativa, que falhou

O primeiro envio morreu com SIGILL antes do `main`. A causa era o `compiler-rt` do CachyOS com AVX-512, não o firmware. Correção e verificação obrigatória em `toolchain.md`, armadilha 1.

## 6. Repetir

Build em `toolchain.md`, seção 5. Depois envie, registre, abra o klog na porta 3232 e lance. O teste do RADV também grava `/app0/radv-smoke.txt`.

O `PPSA99014` foi apagado do console em 2026-12-28, a pedido da pessoa responsável. O `PPSA99161` continua lá.
