# policy-checks.sh: what the tests of the policy share. They source it, write down what the policy has to be like, and end with
# judge. That compiles the policy only twice or so for all of it, since the compiler names every rule that is broken.
#
#   only    DOMAIN TARGET CLASS PERMISSION...  these permissions and no others
#   at_most DOMAIN TARGET CLASS PERMISSION...  no others than these
#   none    DOMAIN TARGET CLASS...             nothing at all
#   may     DOMAIN TARGET CLASS PERMISSION...  these, and maybe others
#   may_not DOMAIN TARGET CLASS PERMISSION...  none of these
#   sealed  DOMAIN TARGET CLASS PERMISSION...  none of these, and the policy refuses every rule that would allow one
#   correct RULE   a neverallow rule that the policy keeps
#   refused RULE   a rule that the policy refuses
#
# A name like app is short for openwave_app_t, app,files stands for both, and not:app,files for all others.
source "$(dirname "${BASH_SOURCE[0]}")/../../../../scripts/tests/checks.sh"
export LC_ALL=C
selinux=$root/userspace/security/selinux
policy=$selinux/openwave.cil
triple=${OPENWAVE_TARGET_TRIPLE:-x86_64-unknown-openwave}
for build in "${OPENWAVE_POLICY_BUILD:-$root/out/boot-build/$triple/policy}" "$root"/out/openwave-*/external/selinux_policy/build; do
    [[ ! -x $build/compile-policy ]] || break
done
[[ -x $build/compile-policy ]] || { echo "There is no compile-policy. Run ./build-openwave selinux first, or set OPENWAVE_POLICY_BUILD."; exit 1; }

# compile [CIL-FILE...]: the policy with these files added
compile()
{
    "$build/compile-policy" policy.out "$(< "$selinux/policy-version")" "$build/kernel.cil" "$build/services.cil" "$policy" "$@" 2>&1
}

# A claim is a neverallow rule, and whether the policy keeps or breaks it. Both lists also have the line of the test.
claims=() refusals=()
only()
{
    local from=${BASH_LINENO[0]} class=$3 granted="${*:4}" pair permission
    [[ $class != filesystem ]] || granted+=" associate" # which every label of a file system needs
    for_pairs "$1" "$2"
    for pair in "${pairs[@]}"; do
        claims+=("keeps $from (neverallow $pair ($class (not ($granted))))")
        for permission in "${@:4}"; do
            claims+=("breaks $from (neverallow $pair ($class ($permission)))")
        done
    done
}
at_most()
{
    local from=${BASH_LINENO[0]} pair granted="${*:4}"
    [[ $3 != filesystem ]] || granted+=" associate"
    for_pairs "$1" "$2"
    for pair in "${pairs[@]}"; do
        claims+=("keeps $from (neverallow $pair ($3 (not ($granted))))")
    done
}
none()
{
    local from=${BASH_LINENO[0]} class pair
    for_pairs "$1" "$2"
    for pair in "${pairs[@]}"; do
        for class in "${@:3}"; do
            [[ $class == filesystem ]] && class+=" (not (associate))" || class+=" (all)"
            claims+=("keeps $from (neverallow $pair ($class))")
        done
    done
}
may()
{
    local from=${BASH_LINENO[0]} pair permission
    for_pairs "$1" "$2"
    for pair in "${pairs[@]}"; do
        for permission in "${@:4}"; do
            claims+=("breaks $from (neverallow $pair ($3 ($permission)))")
        done
    done
}
may_not()
{
    local from=${BASH_LINENO[0]} pair
    for_pairs "$1" "$2"
    for pair in "${pairs[@]}"; do
        claims+=("keeps $from (neverallow $pair ($3 (${*:4})))")
    done
}
sealed()
{
    local from=${BASH_LINENO[0]} pair permission
    for_pairs "$1" "$2"
    for pair in "${pairs[@]}"; do
        for permission in "${@:4}"; do
            refusals+=("$from (allow $pair ($3 ($permission)))")
        done
    done
}
correct() { claims+=("keeps ${BASH_LINENO[0]} $1"); }
refused() { refusals+=("${BASH_LINENO[0]} $1"); }

# Every domain with every target, in pairs
for_pairs()
{
    local domain target domains targets
    types "$1"
    domains=("${found[@]}")
    types "$2"
    targets=("${found[@]}")
    pairs=()
    for domain in "${domains[@]}"; do
        for target in "${targets[@]}"; do
            pairs+=("$domain $target")
        done
    done
}
declare -A others=() # the definitions for names with not:
types()
{
    local word
    found=()
    for word in ${1//[,:]/ }; do
        [[ $word == @(openwave_*|self|not) ]] || word=openwave_${word}_t
        found+=("$word")
    done
    if [[ ${found[0]} == not ]]; then
        word=test_${1//[,:]/_}
        others[$word]="(typeattribute $word) (typeattributeset $word (and (all) (not (${found[*]:1}))))"
        found=("$word")
    fi
}

complain() # LINE TEXT
{
    echo "FAIL ${0##*/}:$1: $2"
    failures=$((failures + 1))
}

# judge [CIL-FILE...]: looks at everything that was written down so far, with these files added to the policy
judge()
{
    local claim number line kind rule
    local -A broken=()
    # Some domain can surely start a process. If that isn't in the report, the compiler hasn't come to these rules at all.
    claims+=("breaks 0 (neverallow openwave_all_types self (process (fork)))")
    printf '%s\n' "${claims[@]#* * }" "${others[@]}" > claims.cil
    compile "$@" claims.cil > report || true
    while read -r number; do
        broken[$number]=yes
    done < <(sed -nE 's/^neverallowx? check failed at claims\.cil:([0-9]+)$/\1/p' report)
    [[ -n ${broken[${#claims[@]}]:-} ]] || { echo "FAIL ${0##*/}: the policy doesn't compile"; cat report; exit 1; }
    sed -nE 's/^(neverallowx?) check failed at (.*)$/\1 \2/p' report | grep -v ' claims\.cil:' > own || true
    while read -r kind rule; do
        complain 0 "the policy breaks its own $kind rule at $rule"
    done < own
    number=0
    for claim in "${claims[@]}"; do
        number=$((number + 1))
        read -r kind line rule <<< "$claim"
        case $kind${broken[$number]:-} in
        keeps | breaksyes) passed=$((passed + 1)) ;;
        keepsyes)
            complain $line "the policy allows what it must not:"
            sed -n "/^neverallowx\? check failed at claims\.cil:$number$/,/^$/p" report | tail -n +2
            ;;
        breaks) complain $line "a permission is missing, as this is true: $rule" ;;
        esac
    done
    claims=() others=()
    judge_refusals "$@"
}

# The compiler names only the first four refused rules for every neverallow rule. Without these, it names the next four.
judge_refusals()
{
    local left=("${refusals[@]}") before=-1 number rule
    while ((${#left[@]} > 0 && ${#left[@]} != before)); do
        before=${#left[@]}
        printf '%s\n' "${left[@]#* }" > refusals.cil
        compile "$@" refusals.cil > report || true
        while read -r number; do
            unset "left[number - 1]"
        done < <(sed -nE 's/^ *(allowx?|typeattributeset) at refusals\.cil:([0-9]+)$/\2/p' report | sort -u)
        left=("${left[@]}")
    done
    passed=$((passed + ${#refusals[@]} - ${#left[@]}))
    for rule in "${left[@]}"; do
        complain "${rule%% *}" "the policy accepts ${rule#* }"
    done
    ((${#left[@]} == 0)) || tail -n 3 report
    refusals=()
}
