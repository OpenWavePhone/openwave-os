#!/bin/bash
# test-file-labels.sh: the labels in file_contexts, and that a wrong one is noticed.
source "$(dirname "$0")/../../../../scripts/tests/checks.sh"
selinux=$root/userspace/security/selinux
"${CC:-cc}" -O2 -Wall -Wextra -Werror "$selinux/tests/file-labels.c" -ldl -o file-labels

check "every path has its label" ./file-labels "$selinux/file_contexts" "$selinux/tests/file-labels.txt"
check "the services come later" refuses "/System/Services/com.openwave.appd/bin/appd" \
    ./file-labels "$selinux/file_contexts" "$selinux/tests/service-labels.txt"

put contexts '/home(/.*)? system_u:object_r:home_t:s0'$'\n''/home/link -l system_u:object_r:link_t:s0'$'\n'
put right $'# A comment\n\nfolder home_t /home\nfile home_t /home/link\nlink link_t /home/link\n'
put wrong $'file home_t /home\nfile other_t /home/a\n'
put unknown $'file home_t /etc\n'
put empty $'# Nothing\n'
put broken $'file home_t\n'
put kind $'socket home_t /home\n'
check "the right labels" says "3 paths" ./file-labels contexts right
check "a wrong label" refuses "wrong:2: /home/a has the label system_u:object_r:home_t:s0 instead of system_u:object_r:other_t:s0" ./file-labels contexts right wrong
check "a path without a label" refuses "/etc has the label (none)" ./file-labels contexts unknown
check "a list without paths" not ./file-labels contexts empty
check "a line that is too short" refuses "broken:1: expected KIND TYPE PATH" ./file-labels contexts broken
check "a kind that doesn't exist" refuses "kind:1: expected KIND TYPE PATH" ./file-labels contexts kind
check "a list that isn't there" refuses "none: No such file" ./file-labels contexts none
check "contexts that aren't there" refuses "none: No such file" ./file-labels none right
finish
