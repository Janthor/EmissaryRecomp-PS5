#!/usr/bin/env bash
# Tarefa 1.4: roda um roteiro fixo em modo determinístico e grava os hashes de cada retrace.
# uso: replay.sh <executável> <disco> <saida.hashes>
# Saída: "<retrace> <ticks> <mem1> <mem2> <checksum de jogo>"; ao lado, <saida>.log e os SHOT/dumps.
# Ambiente opcional: REPLAY_EXTRA (itens a mais no BRAWL_PAD_SCRIPT), REPLAY_SCRIPT (roteiro inteiro),
# NSMBW_DET_HASH_SKIP, NSMBW_DET_DUMP (retraces), REPLAY_LIMIT (segundos, padrão 300),
# REPLAY_USERDATA (conteúdo copiado para UserData antes da rodada; mod: SD/<nome>, e Cache/ com o cartão já
# montado, porque a data de criação gravada ao montar o cartão chega à memória do jogo e muda o checksum),
# NSMBW_DET_HASH (vazio desliga os hashes, que custam ~5 ms por retrace: obrigatório para medir tempo).
# REPLAY_CONFIG (linhas a mais no fim do Config.toml, por exemplo $'[mods]\nsd_codes = "vanilla"').
set -eu
[ $# -eq 3 ] || { echo "uso: $0 <executável> <disco> <saida.hashes>" >&2; exit 2; }
exe=$(realpath "$1"); disc=$(realpath "$2"); out=$(realpath -m "$3")
work=${out%.*}.d
[ ! -e "$work" ] || { echo "já existe: $work" >&2; exit 2; }
free -m | awk '/^Mem/{ if ($NF < 2048) exit 1 }' || { echo "menos de 2 GB de RAM disponível" >&2; exit 2; }
mkdir -p "$work/UserData"
[ -z "${REPLAY_USERDATA:-}" ] || cp -a --reflink=auto "$REPLAY_USERDATA/." "$work/UserData/"

# Pasta de usuário nova: portable.txt ao lado de um link do executável. O link é físico, porque o
# runtime resolve /proc/self/exe.
ln "$exe" "$work/WiiCompiled" 2>/dev/null || cp "$exe" "$work/WiiCompiled"
for f in dsp_coef.bin cacert.pem wii_bootstrap; do ln -s "$(dirname "$exe")/$f" "$work/$f"; done
: > "$work/portable.txt"
cat > "$work/UserData/Config.toml" <<CFG
[paths]
dvd_root = "$disc"

[video]
display_mode = "windowed"
resolution_multiplier = 1.0
msaa = 0
anisotropy = 1
window_width = 640
window_height = 480

[audio]
muted = true

[controller]
wii_remotes = false
CFG
[ -z "${REPLAY_CONFIG:-}" ] || printf '\n%s\n' "$REPLAY_CONFIG" >> "$work/UserData/Config.toml"

# Número de série fixo. Sem isto o runtime o tira do relógio do host ao criar o setting.txt
# (nand_settings.h, GenerateSerial), e ele aparece na MEM1 em 80003848. Mesma cifra do EncodeNew.
mkdir -p "$work/UserData/NAND/title/00000001/00000002/data"
python3 - "$work/UserData/NAND/title/00000001/00000002/data/setting.txt" <<'PY'
import sys
texto = b"".join(l + b"\r\n" for l in (b"AREA=EUR", b"MODEL=RVL-001(EUR)", b"DVD=0", b"MPCH=0x7FFE",
                 b"CODE=LEH", b"SERNO=100000000", b"VIDEO=PAL", b"GAME=EU"))
chave, saida = 0x73B5DBFA, bytearray(256)
for i, c in enumerate(texto):
    saida[i] = c ^ (chave & 0xFF)
    assert saida[i], "byte nulo: trocar o número de série"
    chave = (chave << 1 | chave >> 31) & 0xFFFFFFFF
open(sys.argv[1], "wb").write(saida)
PY

# Roteiro, contado em frames a partir de cada cena: Group > Brawl, P2 vira CPU (nível 3, personagem
# aleatório), Mario, estágio aleatório, luta de 2 min. Aleatório também sai igual: o relógio é virtual.
# "0:IDLE" mantém o controle 1 conectado entre os apertos (o nome não é botão).
roteiro="0:IDLE:1000000;scStrap*120:A;scBoot*60:A;scTitle+300:START;muMenuMain+200:A;muMenuMain+320:A"
roteiro+=";scSelctCharacter+200:SRIGHT:15;scSelctCharacter+240:A;scSelctCharacter+340:SLEFT:15"
roteiro+=";scSelctCharacter+360:SUP:40;scSelctCharacter+420:A;scSelctCharacter+540:START;scSelStage+120:A"
roteiro+=";scMelee*211:SRIGHT:50;scMelee*307:SLEFT:50;scMelee*37:A;scMelee*131:B;scMelee*173:X:12"
roteiro+=";scMelee*263:SDOWN+B;scMelee*199:SRIGHT+A;scMelee*149:R:20;scMelee*331:Z"
roteiro+=";scMelee+900:SHOT;scMelee+3000:SHOT;scVsResult+300:SHOT;scVsResult+360:EXIT"
script=${REPLAY_SCRIPT:-$roteiro}
[ -z "${REPLAY_EXTRA:-}" ] || script="$script;$REPLAY_EXTRA"

cd "$work"
# Fora do hash: só 804951c0-80495240 (128 bytes), duas cópias de EFB 4x4 RGBA8 que a GPU do host escreve
# de forma assíncrona (aurora, efb_ram::encode via drain_async_events). Depende do tempo e da GPU.
# Janela oculta, e nenhum controle físico: o que a pessoa apertar não pode entrar no replay.
# NSMBW_INPUT_SCRIPT vazio: só tira o cartão de abertura, que senão engole a resposta ao aviso de save novo.
status=0
env -u VK_DRIVER_FILES -u VK_LOADER_LAYERS_ENABLE -u VK_ADD_LAYER_PATH \
    AURORA_HIDDEN_WINDOW=1 WIICOMPILED_NO_POPUP=1 NSMBW_INPUT_SCRIPT= \
    SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x0000/0x0001 SDL_JOYSTICK_HIDAPI=0 \
    NSMBW_DETERMINISTIC=1 NSMBW_DET_HASH="${NSMBW_DET_HASH-$out:1}" \
    NSMBW_DET_HASH_SKIP="${NSMBW_DET_HASH_SKIP-804951c0-80495240}" BRAWL_PAD_SCRIPT="$script" \
    MKW_EXIT_AFTER_SECONDS="${REPLAY_LIMIT:-300}" \
    ./WiiCompiled > "${out%.*}.log" 2>&1 || status=$?
rm -f "$work/WiiCompiled"
# 0: o roteiro chegou ao EXIT. 3: estourou o limite de tempo.
[ -e "$out" ] && linhas=$(wc -l < "$out") || linhas=0
echo "exit=$status linhas=$linhas script=$script"
exit $status
