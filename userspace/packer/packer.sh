# packer.sh: what openwave-pack and sourcecreator share. They source it; it is not a program itself.
set -Eeuo pipefail
shopt -s nullglob
export LC_ALL=C.UTF-8

fail()
{
    printf '%s: %s\n' "$program" "$*" >&2
    exit 1
}

wrong_usage()
{
    printf '%s: %s (see %s --help)\n' "$program" "$*" "${0##*/}" >&2
    exit 2
}

# read_options "NAMES" "$@" puts the options, given as --name=value or --name value, into option[name], and all other words
# into rest. "name!" has no value and is "yes" when it is there; "name?word" may have one, and is "word" without it.
declare -A option=()
rest=()
read_options()
{
    local names=" $1 " word name
    shift
    while (($#)); do
        word=$1
        shift
        case $word in
        -h | --help)
            usage
            exit
            ;;
        --)
            rest+=("$@")
            return
            ;;
        --*) ;;
        -?*) wrong_usage "there is no option $word" ;;
        *)
            rest+=("$word")
            continue
            ;;
        esac
        name=${word%%=*} name=${name#--}
        case $names in
        *" $name! "*)
            [[ $word != *=* ]] || wrong_usage "--$name has no value"
            option[$name]=yes
            ;;
        *" $name "* | *" $name?"*)
            if [[ $word == *=* ]]; then
                option[$name]=${word#*=}
            elif (($#)) && [[ $1 != -* ]]; then
                option[$name]=$1
                shift
            elif [[ $names == *" $name?"* ]]; then
                option[$name]=${names#*" $name?"}
                option[$name]=${option[$name]%% *}
            else
                wrong_usage "--$name needs a value"
            fi
            option[$name]=${option[$name]/#\~\//$HOME/} # the shell leaves a ~/ behind the = alone
            ;;
        *) wrong_usage "there is no option --$name" ;;
        esac
    done
}

# read_toml FILE WHAT reads a TOML file: toml[id], toml[sandbox.profile], and toml[file.0.path] for the first [[file]].
# kind_of has the same names. It says string, number (also for true, false and dates), list, table or tables; toml[file] is
# the number of [[file]] tables. Lists and {tables} are only skipped, as no tool needs them. WHAT begins every message.
declare -A toml=() kind_of=()
read_toml()
{
    local what=$2 table= line= value kind name at=0 lines=()
    local part="([A-Za-z0-9_-]+|\"[^\"\\\\]*\"|'[^']*')" blank=$'[ \t]*'
    local key="$part($blank\\.$blank$part)*" end="$blank(#.*)?\$"
    toml=() kind_of=()
    [[ -r $1 ]] || fail "$what: cannot be read"
    mapfile -t lines < "$1"
    lines=("${lines[@]%$'\r'}")
    while next_line; do
        if [[ $line =~ ^$blank(#.*)?$ ]]; then
            continue
        elif [[ $line =~ ^$blank\[\[$blank($key)$blank\]\]$end ]]; then
            toml_name "${BASH_REMATCH[1]}"
            [[ ${kind_of[$name]:-tables} == tables ]] || toml_wrong "$name is there twice"
            kind_of[$name]=tables
            table=$name.${toml[$name]:=0}.
            toml[$name]=$((toml[$name] + 1))
        elif [[ $line =~ ^$blank\[$blank($key)$blank\]$end ]]; then
            toml_name "${BASH_REMATCH[1]}"
            [[ -z ${kind_of[$name]:-} ]] || toml_wrong "$name is there twice"
            kind_of[$name]=table toml[$name]=
            table=$name.
        elif [[ $line =~ ^$blank($key)$blank=$blank ]]; then
            line=${line:${#BASH_REMATCH[0]}}
            toml_name "$table${BASH_REMATCH[1]}"
            toml_value
            [[ $line =~ ^$end ]] || toml_wrong "there is more behind the value of $name"
            [[ -z ${kind_of[$name]:-} ]] || toml_wrong "$name is there twice"
            kind_of[$name]=$kind toml[$name]=$value
        else
            toml_wrong "neither a table nor a value"
        fi
    done
}

toml_wrong()
{
    fail "$what: line $at: $*"
}

next_line()
{
    ((at < ${#lines[@]})) || return 1
    line=${lines[at]}
    at=$((at + 1))
    [[ ${line//$'\t'/} != *[[:cntrl:]]* ]] || toml_wrong "a control character"
}

# Without quotes and blanks. A table inside a [[table]] belongs to the last one of those.
toml_name()
{
    name=${1//[\"\' $'\t']/}
    local first=${name%%.*}
    if [[ $name != "$table"* && $name == *.* && ${kind_of[$first]:-} == tables ]]; then
        name=$first.$((toml[$first] - 1)).${name#*.}
    fi
}

# The value at the beginning of line goes into value and kind. line is what follows it then.
toml_value()
{
    local quote depth=0
    local basic='^"(([^"\\]|\\.)*)"' literal="^'([^']*)'" number='^([+-]?[0-9][0-9A-Za-z_:.+-]*( [0-9]{2}:[0-9:.Z+-]+)?|[+-]?inf|[+-]?nan|true|false)'
    value= kind=string
    case $line in
    "'''"* | '"""'*)
        quote=${line:0:3} line=${line:3}
        # A line end right behind the quotes doesn't count.
        [[ -n $line ]] || next_line || toml_wrong "a text without an end"
        while [[ $line != "$quote"* ]]; do
            if [[ -z $line ]]; then
                value+=$'\n'
                next_line || toml_wrong "a text without an end"
            elif [[ $quote == "'''" ]]; then
                value+=${line%%"'''"*}
                [[ $line == *"'''"* ]] && line="'''"${line#*"'''"} || line=
            elif [[ $line =~ ^([^\"\\]|\\.)+ ]]; then
                value+=${BASH_REMATCH[0]}
                line=${line:${#BASH_REMATCH[0]}}
            else
                value+=${line:0:1} # a quote, or a \ at the end of the line
                line=${line:1}
            fi
        done
        line=${line:3}
        # One or two more quotes are the end of the text.
        while [[ $line == "${quote:0:1}"* && $((depth++)) -lt 2 ]]; do
            value+=${quote:0:1}
            line=${line:1}
        done
        [[ $quote == "'''" ]] || toml_escapes
        ;;
    '"'*)
        [[ $line =~ $basic ]] || toml_wrong "a text without an end"
        value=${BASH_REMATCH[1]} line=${line:${#BASH_REMATCH[0]}}
        toml_escapes
        ;;
    "'"*)
        [[ $line =~ $literal ]] || toml_wrong "a text without an end"
        value=${BASH_REMATCH[1]} line=${line:${#BASH_REMATCH[0]}}
        ;;
    '['* | '{'*)
        while :; do
            case $line in
            '['* | '{'*) depth=$((depth + 1)) line=${line:1} ;;
            ']'* | '}'*)
                line=${line:1}
                ((--depth)) || break
                ;;
            '"'* | "'"*) toml_value ;;
            '' | '#'*) next_line || toml_wrong "a list without an end" ;;
            *) line=${line:1} ;;
            esac
        done
        kind=list value=
        ;;
    *)
        [[ $line =~ $number ]] || toml_wrong "no value"
        value=${BASH_REMATCH[0]} kind=number line=${line:${#BASH_REMATCH[0]}}
        ;;
    esac
}

# Puts the characters into value that a \ stands for
toml_escapes()
{
    local left=$value character digits line_end=$'^[ \t]*\n[ \t\n]*'
    value=
    while [[ $left == *\\* ]]; do
        value+=${left%%\\*} left=${left#*\\}
        case ${left:0:1} in
        b) character=$'\b' ;;
        t) character=$'\t' ;;
        n) character=$'\n' ;;
        f) character=$'\f' ;;
        r) character=$'\r' ;;
        '"' | \\) character=${left:0:1} ;;
        u | U)
            [[ $left =~ ^(u([0-9A-Fa-f]{4})|U([0-9A-Fa-f]{8})) ]] || toml_wrong "a wrong \\${left:0:1}"
            digits=${BASH_REMATCH[2]}${BASH_REMATCH[3]}
            ((16#$digits > 0 && 16#$digits <= 0x10ffff && (16#$digits < 0xd800 || 16#$digits > 0xdfff))) || toml_wrong "no such character: $digits"
            printf -v character "\\U$digits"
            left=${left:${#digits}}
            ;;
        *)
            # At the end of a line, all blanks up to the next word don't count.
            [[ $left =~ $line_end ]] || toml_wrong "a wrong \\${left:0:1}"
            left=" ${left:${#BASH_REMATCH[0]}}" character=
            ;;
        esac
        value+=$character left=${left:1}
    done
    value+=$left
}
