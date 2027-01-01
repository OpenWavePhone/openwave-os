#!/bin/bash
# host-tools.sh --stamp=FILE --required NAME... --optional NAME...: checks that this computer has the programs of the build
source "$(dirname "$0")/functions.sh"
kind=required stamp= lines=() missing=() absent=()
for word; do
    case $word in
    --stamp=*) stamp=${word#*=} ;;
    --required | --optional) kind=${word#--} ;;
    --*) fail "host-tools.sh has no option $word" ;;
    *)
        if ! path=$(type -P "$word"); then
            lines+=("$kind $word missing")
            [[ $kind == required ]] && missing+=("$word") || absent+=("$word")
            continue
        fi
        version=$(timeout 20 "$path" --version 2> /dev/null < /dev/null) || version=
        lines+=("$kind $word $path $(head -n 1 <<< "$version")")
        ;;
    esac
done
[[ -n $stamp ]] || fail "host-tools.sh: --stamp is missing"
((${#missing[@]} == 0)) || fail "required host tools missing: ${missing[*]}"
printf '%s\n' "${lines[@]}" | write_if_changed "$stamp"
echo "host tools checked${absent:+; optional missing: ${absent[*]}}"
