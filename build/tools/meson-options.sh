#!/bin/bash
# meson-options.sh: GN asks it for Meson's words that turn off all features which a module would turn on by itself
source "$(dirname "$0")/functions.sh"
read_options "root module+ exclude+ value?" "$@"
for module in ${option[module]}; do
    file=${option[root]}/$module/meson.options
    [[ -f $file ]] || fail "$file is missing"
    while read -r name; do
        [[ $'\n'${option[exclude]}$'\n' == *$'\n'$name$'\n'* ]] || echo "-D$module:$name=${option[value]:-disabled}"
    done < <(tr '\n' ' ' < "$file" | grep -oP "option\('\K[^']+(?=',\s*type\s*:\s*'feature',\s*value\s*:\s*'auto')")
done
