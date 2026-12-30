#!/bin/sh
# SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
# 用 ER5 C++ SDK 建置 EPOCDOS.EXE / build with the ER5 C++ SDK for Linux
#   . /path/to/start_epoc_sdk.sh
#   DTRE=/path/to/dtre DIME=/path/to/dime frontends/epoc/build.sh
# makmake 要求專案在 $EPOCROOT 底下，所以用符號連結指回來
# makmake wants the project under $EPOCROOT, hence the symbolic links
set -eu
here=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
repo=$(CDPATH='' cd -- "$here/../.." && pwd -P)
: "${EPOCROOT:?source start_epoc_sdk.sh first}" "${DTRE:?path to dtre}" "${DIME:?path to dime}"
# 在 SDK 裡排出 epocdos.mmp 期待的目錄。/ Lay out in the SDK the folders that epocdos.mmp expects.
prj=$EPOCROOT/epocdos
mkdir -p "$prj"
ln -sfn "$repo/src" "$prj/src"
ln -sfn "$repo/frontends" "$prj/frontends"
ln -sfn "$(realpath "$DTRE")" "$prj/dtre"
ln -sfn "$(realpath "$DIME")" "$prj/dime"
rel=$EPOCROOT/epoc32/release/marm/rel
# makmake 由 .mmp 產生 makefile，下面再調整編譯選項。/ makmake turns the .mmp into a makefile, adjusted below.
cd "$prj/frontends/epoc"
makmake epocdos marm
# 候選字上限同 DIME 的 build.sh / the candidate limit used by DIME's own build
sed -i 's/-D__EPOC32__/-D__EPOC32__ -DDIME_MAX_CAND=200/; s/ -O / -O2 /g' epocdos.marm
make -f epocdos.marm rel
rm -f epocdos.marm
ls -l "$rel/epocdos.exe"
