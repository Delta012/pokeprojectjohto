#!/bin/sh
# SPDX-License-Identifier: MIT
#
# Remove every build product this tree can regenerate, plus the directories it leaves empty.
#
# The checkout's own ignore rules are the file list. The root `.gitignore` names the classes
# (.narc, .naix, .bin, .o, .d, .lz, graphics leaves, lcf/response, …) and each producer area
# carries a nested one (files/msgdata/msg/.gitignore, files/msgdata/.gitignore for headers.done,
# files/.gitignore for the stripped arcs files/a/X/Y/Z, lib/include/nitro/fx/.gitignore,
# lib/dsprot/.gitignore, …). `git ls-files --others` lists only paths outside the index, so
# tracked inputs — the `!` negations listed in tools/devtools/shipped_inputs.txt,
# rom_header_template.sbin, every decompiled source — are never candidates.
#
# ROOTS bounds the sweep: everything the build writes lands under one of them, so gitignored user
# files outside them (baserom.*, saves, savestates, asmdiff scratch, ctx.c, diff.txt) survive.
# tools/ is excluded outright — the metroskrew payload and the host tools are inputs, not products;
# they go with `make clean-skrew` and `make clean-tools`. core.excludesFile is emptied so a
# developer's global ignore cannot nominate unrelated files.
#
# usage: clean_tree.sh [project-root]      (default: the working directory)

set -e

root=${1:-.}
cd "$root"

git rev-parse --is-inside-work-tree >/dev/null 2>&1 || {
    echo "clean_tree.sh: needs a git checkout; the ignore rules are the file list" >&2
    exit 1
}

ROOTS='build sub lib files include asm src heartgold.us soulsilver.us'

# 1. every regenerable file: ignored, non-tracked, under a build root.
git -c core.excludesFile=/dev/null ls-files -z --others --ignored --exclude-standard -- $ROOTS |
    xargs -r -0 rm -f --

# 2. prune the directories that emptied. -delete implies -depth, so parents are visited after
#    their children and one pass removes whole chains (lib/syscall/build/IPKE/…, files/a/0/…).
#    The next build recreates what it needs: common.mk mkdir -p's ALL_BUILDDIRS every run, and the
#    data rules mkdir -p their own output directories.
find . -mindepth 1 -type d -empty \
    ! -path './.git'  ! -path './.git/*' \
    ! -path './tools' ! -path './tools/*' \
    ! -path './.venv' ! -path './.venv/*' \
    ! -path './.local-tools' ! -path './.local-tools/*' \
    ! -path './.idea' ! -path './.idea/*' \
    ! -path './.vscode' ! -path './.vscode/*' \
    -delete
