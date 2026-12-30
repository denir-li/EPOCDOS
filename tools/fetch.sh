#!/bin/sh
# SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent
# 下載不收進 repo 的檔案，並核對 SHA-256：FreeDOS 開機片（含 GPL 程式）、BoutiqueBitmap 字型（OFL）
# Fetches what is kept out of the repo and checks SHA-256: the FreeDOS floppy (GPL programs) and the fonts (OFL)
#   fetch.sh 目錄 / DIR      離線時自己把檔案放進去即可 / offline: put the files there yourself
set -eu
dir=$1; mkdir -p "$dir"
get() { # 檔名 name、SHA-256、網址 URL
    f=$dir/$1
    if [ ! -f "$f" ]; then
        echo "下載 / fetching $1"
        curl -fsSL -o "$f.part" "$3"
        mv "$f.part" "$f"
    fi
    echo "$2  $f" | sha256sum -c - >/dev/null || { echo "SHA-256 不符 / mismatch: $f" >&2; exit 1; }
}
raw=https://raw.githubusercontent.com
get fd.img 1c188efcde11ecbd384e5fe7f4be6584eeeec21316a579f9b75934ea8f8ff80c \
    $raw/adriancable/8086tiny/c79ca2a34d96931d55ef724c815b289d0767ae3a/fd.img
get BoutiqueBitmap9x9_1.93.ttf 7210391e4252471fbd9b62f65d86f1f7bcdc7f8beb4fc1feeb3ad8b65a0e85e8 \
    $raw/scott0107000/BoutiqueBitmap9x9/0f343adff9fbc63267d8bcdf2bb5dd32b4d7b701/BoutiqueBitmap9x9_1.93.ttf
get BoutiqueBitmap7x7_1.71.ttf 4448dfd8ff0401b09924522888d3c708bfe1937e8114f0a62abe312018581c31 \
    $raw/scott0107000/BoutiqueBitmap7x7/b174bc547dfaad118642316f279b4fec82ca7121/BoutiqueBitmap7x7_1.71.ttf
