#!/usr/bin/env bash
# Tarefa 5.5: uma rodada do teste do save entre mods (PC). Parte do NAND de <nand_in>, joga uma luta
# até o resultado, volta aos menus (autosave) e guarda em <dir>/<nome> o NAND, o log e as capturas.
# uso: save_mods.sh <dir> <nome> <sd_codes> <nand_in|-> <executável> <disco> <userdata-base>
# <userdata-base>: SD/, mods/ e Cache/ com o cartão montado. "-" = sem save.
set -eu
[ $# -eq 7 ] || { sed -n '2,5p' "$0" >&2; exit 2; }
dir=$(realpath -m "$1"); name=$2; sd=$3; nand=$4; exe=$5; disc=$6; base=$7
here=$(dirname "$(realpath "$0")")
out=$dir/$name; [ ! -e "$out" ] || { echo "já existe: $out" >&2; exit 2; }
mkdir -p "$out"
cp -a --reflink=auto "$base" "$out/seed"
rm -rf "$out/seed/NAND"
[ "$nand" = - ] || cp -a "$nand" "$out/seed/NAND"
# SHOT no boot: um aviso de save corrompido apareceria aqui.
s="0:IDLE:1000000;scStrap*120:A;scBoot+20:SHOT;scBoot*60:A;scBoot+100:SHOT;scBoot+200:SHOT;scBoot+400:SHOT"
up=40
case $sd in
  vanilla) s+=";scTitle+200:SHOT;scTitle+300:START;muMenuMain+150:SHOT;muMenuMain+200:A;muMenuMain+320:A" ;;
  Project+) up=32 ;;
  *) up=16 ;;
esac
s+=";scSelctCharacter+150:SHOT;scSelctCharacter+200:SRIGHT:15;scSelctCharacter+240:A;scSelctCharacter+340:SLEFT:15"
# PICK: movimento do P1 até o personagem (padrão: sobe $up frames), para escolher um lutador só do mod.
s+=";scSelctCharacter+360:${PICK:-SUP:$up};scSelctCharacter+420:A;scSelctCharacter+500:SHOT;scSelctCharacter+540:START;scSelStage+120:A"
s+=";scMelee+600:SHOT;scMelee+900:START;scMelee+980:L+R+A+START;scVsResult*90:A;scVsResult*130:START"
s+=";scVsResult+500:B:120;scVsResult+700:B:120;scVsResult+1000:SHOT;scPrizeInfo+40:SHOT;scPrizeInfo*60:A;scVsResult+1500:B:120;scVsResult+1800:B:120;scVsResult+2100:B:120;scVsResult+2600:SHOT;scVsResult+2700:EXIT"
status=0
REPLAY_USERDATA=$out/seed REPLAY_CONFIG="$(printf '[mods]\nsd_codes = "%s"' "$sd")" REPLAY_SCRIPT=$s \
  NSMBW_DET_HASH= BRAWL_UNTHROTTLED=1 BRAWL_JIT=0 REPLAY_LIMIT=${REPLAY_LIMIT:-200} \
  "$here/replay.sh" "$exe" "$disc" "$out/run.hashes" > "$out/replay.out" || status=$?
log=$out/run.log
cp -a "$out/run.d/UserData/NAND" "$out/NAND" && rm -rf "$out/NAND/tmp"
for f in "$out"/run.d/shot*.bmp; do [ -e "$f" ] && mv "$f" "$out/"; done
rm -rf "$out/run.d" "$out/seed"
(cd "$out" && ls shot*.bmp >/dev/null 2>&1 && magick montage -label %t $(ls shot*.bmp | sort -V) -tile 3x -geometry 420x315+4+4 shots.png) || true
data=$out/NAND/title/00010000/52534245/data
(cd "$data" 2>/dev/null && sha256sum * > "$out/save.sha256") || true
echo "== $name sd=$sd exit=$status"
grep -E "padscript\] frame [0-9]+: scene" "$log" | sed 's/.*frame \([0-9]*\): scene /\1:/' | grep -v scMemory | tr '\n' ' '; echo
echo "deletes=$(grep -c "NANDDelete '/title/00010000" "$log") writes: $(grep -oE 'File Write \(NAND\): /[a-z0-9]+\.(bin|vff)' "$log" | awk '{print $NF}' | sort | uniq -c | tr '\n' ' ')"
grep -E "NANDOpen: FAILED.*52534245" "$log" | grep -oE "data/[a-z0-9._]+'" | sort | uniq -c | tr '\n' ' '; echo
grep -iE "corrupt|\[sd\]|assert|fatal|crash" "$log" | head -5 | cut -c1-160
cut -c1-12,65- "$out/save.sha256" 2>/dev/null | tr '\n' ' '; echo
