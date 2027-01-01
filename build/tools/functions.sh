# functions.sh: what the shell steps of the build share. They source it; it is not a step itself.
set -Eeuo pipefail
shopt -s nullglob
umask 022

fail()
{
    echo "ERROR: $*" >&2
    exit 1
}

# read_options "NAMES" "$@" puts the step's options, given as --name=value or --name value, into option[name].
# A name alone is an option that has to be there. "name?" may be missing, "name+" may be there any number of times (one
# value a line), and "name!" has no value and is "yes" when it is there.
declare -A option
read_options()
{
    local - names=" ${1//$'\n'/ } " word name value
    set -f # "name?" isn't meant as the name of a file
    shift
    for name in $names; do
        [[ $name != *[?+!] ]] || option[${name%[?+!]}]=
    done
    while (($#)); do
        word=$1
        shift
        name=${word%%=*}
        name=${name#--}
        if [[ $names == *" $name! "* ]]; then
            option[$name]=yes
            continue
        fi
        if [[ $word == --*=* ]]; then
            value=${word#*=}
        elif [[ $word == --* ]] && (($#)); then
            value=$1
            shift
        else
            fail "${0##*/}: $word needs a value"
        fi
        case $names in
        *" $name "* | *" $name? "*) option[$name]=$value ;;
        *" $name+ "*) option[$name]+=${option[$name]:+$'\n'}$value ;;
        *) fail "${0##*/} has no option --$name" ;;
        esac
    done
    for name in $names; do
        [[ $name == *[?+!] || -n ${option[$name]:-} ]] || fail "${0##*/}: --$name is missing"
    done
}

# Writes what it reads into FILE. If FILE has that text already, it keeps its time, and nothing that depends on it is done
# again.
write_if_changed()
{
    mkdir -p -- "$(dirname -- "$1")"
    cat > "$1.partial"
    if cmp -s -- "$1.partial" "$1"; then
        rm -f -- "$1.partial"
    else
        mv -f -- "$1.partial" "$1"
    fi
}

# write_depfile FILE STAMP reads names that end with a zero byte and tells Ninja that the stamp depends on those files.
# Ninja can't read names with a line break, a tab or ^.
write_depfile()
{
    { printf '%s:' "$2"; sed -z '/[\^\n\r\t]/d; s/\$/$$/g; s/[ #]/\\&/g; s/^/ /' | tr -d '\0'; echo; } | write_if_changed "$1"
}

# logged LOG COMMAND... keeps what a command says in LOG, and shows the end of it if the command fails
logged()
{
    local log=$1 code=0
    shift
    mkdir -p -- "$(dirname -- "$log")"
    echo "+ $*" >> "$log"
    "$@" >> "$log" 2>&1 < /dev/null || code=$?
    if ((code)); then
        tail -n 40 -- "$log" >&2
        fail "$1 failed ($code); full log: $log"
    fi
}

sha256_of()
{
    sha256sum -- "$1" | cut -d ' ' -f 1
}

# Changes with any file in a folder, its mode, its owner or its name
sum_of_tree()
{
    (
        cd "$1"
        find . -printf '%P %y %m %U %G %l\n' | LC_ALL=C sort
        find . -type f -print0 | LC_ALL=C sort -z | xargs -0r sha256sum
    ) | sha256sum | cut -d ' ' -f 1
}
