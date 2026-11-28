#!/bin/bash
# tools/inventory/inventory.sh - compare the shared host modules of two game repositories at pinned commits (docs/inventory.md).
#
#   tools/inventory/inventory.sh <repoA> <commitA> <repoB> <commitB> [modules.txt] [--files]
#
# Read only: each commit is taken with `git archive` into a temporary directory ($TMPDIR), never from the working tree, so
# a dirty checkout or a busy worktree does not change the result. Nothing is built.
#
# modules.txt (default: modules.txt beside this script): one module per line, `name  pathsA  pathsB`, whitespace separated;
# a paths field is a directory or a comma-separated list of files ("-" for none). Files are paired by their path relative to
# the directory, or by basename for file lists.
#
# Three diff sizes per pair, each the count of changed lines (diff's `<` and `>` lines):
#   raw      the files as they are
#   renamed  after the game names are made the same: RAC<n> / rac<n> / Rac<n> -> RACX / racx / Racx, R<n><Capital> -> RX<Capital>
#   code     renamed, then comments (// to the end of the line; # lines in Python / CMake / shell), trailing and blank lines
#            removed, compared with diff -w
# A file is "code-identical" when its code count is 0.
set -u
export LC_ALL=C  # (sort and join must agree on the order)
if [ $# -lt 4 ]; then sed -n '2,20p' "$0"; exit 2; fi
A=$1; CA=$2; B=$3; CB=$4; shift 4
MODS=$(dirname "$0")/modules.txt
FILES=0
for x in "$@"; do case "$x" in --files) FILES=1 ;; *) MODS=$x ;; esac; done

T=$(mktemp -d "${TMPDIR:-/tmp}/rac-inventory.XXXXXX")
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/a" "$T/b"
paths_of() { awk '!/^#/ && NF>=3 { print $'"$1"' }' "$MODS" | tr ',' '\n' | grep -v '^-$' | sort -u; }
# (git archive fails on a path the commit lacks: take each one that exists)
for p in $(paths_of 2); do git -C "$A" cat-file -e "$CA:$p" 2>/dev/null && git -C "$A" archive "$CA" "$p" | tar -x -C "$T/a"; done
for p in $(paths_of 3); do git -C "$B" cat-file -e "$CB:$p" 2>/dev/null && git -C "$B" archive "$CB" "$p" | tar -x -C "$T/b"; done

renamed() { sed -E 's/RAC[0-9]/RACX/g; s/rac[0-9]/racx/g; s/Rac[0-9]/Racx/g; s/R[0-9]([A-Z])/RX\1/g' "$1"; }
code() {
    case "$1" in
        *.py|*.cmake|*CMakeLists.txt|*.sh|*pre-commit|*.txt) renamed "$1" | sed -E 's/^[[:space:]]*#.*$//' ;;
        *) renamed "$1" | sed -E 's#//.*$##' ;;
    esac | sed -E 's/[[:space:]]+$//' | grep -v '^[[:space:]]*$'
}
count() { diff "$@" 2>/dev/null | grep -c '^[<>]'; }

# the files of one side of a module: "key<TAB>path", key = path relative to the directory, or the basename
list() {
    local root=$1 spec=$2
    [ "$spec" = "-" ] && return
    if [ -d "$root/$spec" ]; then
        (cd "$root/$spec" && find . -type f ! -name '*.pyc' | sed 's#^\./##' | LC_ALL=C sort) | awk -v p="$spec" '{ print $0 "\t" p "/" $0 }'
    else
        echo "$spec" | tr ',' '\n' | while read -r f; do [ -f "$root/$f" ] && printf '%s\t%s\n' "$(basename "$f")" "$f"; done
    fi
}

printf '| module | files A / B / both | lines A / B | raw | renamed | code | code-identical files |\n'
printf '|---|---|---|---|---|---|---|\n'
DETAIL=""
while read -r name pa pb; do
    case "$name" in ''|\#*) continue ;; esac
    list "$T/a" "$pa" > "$T/la"; list "$T/b" "$pb" > "$T/lb"
    na=$(wc -l < "$T/la"); nb=$(wc -l < "$T/lb")
    join -t $'\t' <(LC_ALL=C sort "$T/la") <(LC_ALL=C sort "$T/lb") > "$T/both"
    nboth=$(wc -l < "$T/both")
    la=0; lb=0; r=0; n=0; c=0; same=0
    while IFS=$'\t' read -r key fa fb; do
        x=$(wc -l < "$T/a/$fa"); y=$(wc -l < "$T/b/$fb"); la=$((la + x)); lb=$((lb + y))
        dr=$(count "$T/a/$fa" "$T/b/$fb"); dn=$(count <(renamed "$T/a/$fa") <(renamed "$T/b/$fb"))
        dc=$(count -w <(code "$T/a/$fa") <(code "$T/b/$fb"))
        r=$((r + dr)); n=$((n + dn)); c=$((c + dc)); [ "$dc" = 0 ] && same=$((same + 1))
        DETAIL+="| $name | $fa | $fb | $x / $y | $dr | $dn | $dc |"$'\n'
    done < "$T/both"
    printf '| %s | %s / %s / %s | %s / %s | %s | %s | %s | %s |\n' "$name" "$na" "$nb" "$nboth" "$la" "$lb" "$r" "$n" "$c" "$same"
done < "$MODS"
if [ $FILES = 1 ]; then
    printf '\n| module | file A | file B | lines A / B | raw | renamed | code |\n|---|---|---|---|---|---|---|\n%s' "$DETAIL"
fi
