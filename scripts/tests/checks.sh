# checks.sh: what the shell tests share. They source it. They are in an empty folder then, which goes away at the end.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
failures=0 passed=0

check() # DESCRIPTION COMMAND...
{
    if "${@:2}" > said 2>&1; then passed=$((passed + 1)); else echo "FAIL $1"; sed 's/^/     /' said | head -n 20; failures=$((failures + 1)); fi
}
refuses() # PART COMMAND...: the command fails, and its errors name PART
{
    local code=0
    "${@:2}" > output 2> errors || code=$?
    cat output errors
    ((code)) && grep -qF -- "$1" errors
}
says() { [[ $("${@:2}") == *"$1"* ]]; }        # PART COMMAND...
same() { [[ $1 == "$2" ]] || { echo "$1"; echo "instead of"; echo "$2"; return 1; }; }
holds() { grep -qF -- "$2" "$1"; }              # FILE PART
lacks() { ! grep -qF -- "$2" "$1"; }
absent() { [[ ! -e $1 && ! -L $1 ]]; }
not() { ! "$@"; }
unchanged() # FILE COMMAND...: the command doesn't write the file again
{
    local before
    before=$(stat -c %y "$1")
    "${@:2}" && same "$(stat -c %y "$1")" "$before"
}
put() # FILE [TEXT]
{
    mkdir -p "$(dirname "$1")"
    printf '%s' "${2:-}" > "$1"
}
program() { put "$1" "#!/bin/sh"$'\n'"$2"$'\n'; chmod 755 "$1"; }
# until_true COMMAND...: tries it for 10 seconds, or as many as $patience says
until_true()
{
    local i
    for ((i = 0; i < ${patience:-10} * 20; i++)); do
        ! "$@" > /dev/null 2>&1 || return 0
        sleep 0.05
    done
    "$@"
}
stop_program() # [PID...]
{
    (($# > 0)) || return 0
    kill "$@" 2> /dev/null || true
    wait "$@" 2> /dev/null || true
}
finish()
{
    echo "$passed passed, $failures failed"
    ((failures == 0))
}
