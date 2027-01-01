#!/bin/bash
# test-android-display.sh: the extension android-display. It lets the shell reach Android's display service, and nobody else.
source "$(dirname "$0")/policy-checks.sh"
half=$root/userspace/half/policies/half.cil extension=$selinux/android-display/android-display.cil
if [[ ! -f $half ]] || lacks "$build/services.cil" openwave_half; then
    echo "skipped: it needs HALF, and a policy that was built with its extension (OPENWAVE_POLICY_BUILD)"
    exit
fi

# Without the extension, all of this is closed
may_not shell half_guest binder call
may_not half_guest shell binder call
may_not shell half_binder chr_file open
may_not shell half_vendor file execute
may_not half_guest dma_heap chr_file open ioctl
may_not half_guest gpu chr_file open
sealed half_guest dma_heap chr_file open
judge "$half"

# With it, the shell reaches the service, and the service its memory
may shell half_guest binder call
may half_guest shell binder call
may shell half_binder chr_file open
may shell half_vendor file execute
may half_guest dma_heap chr_file open ioctl
may half_guest gpu chr_file open

# The memory stays closed for everybody else
sealed app,shell,appd,android,system,half_backend,half_android dma_heap chr_file open
sealed half_guest dma_heap chr_file write
refused '(allowx openwave_half_guest_t openwave_dma_heap_t (ioctl chr_file (0x4801)))'

# Applications and the shell stay confined
sealed app android_gpu,half_binder chr_file open
sealed app half_guest binder call
sealed app half_vendor file execute
sealed shell self binder set_context_mgr
sealed shell half_vendor file write execute_no_trans
sealed shell half_guest process ptrace
sealed shell binder_control chr_file open
refused '(allowx openwave_shell_t openwave_half_binder_t (ioctl chr_file (0x6207)))'
judge "$half" "$extension"

# Nobody can join those who may open the memory
echo '(typeattributeset openwave_dma_heap_allocator (openwave_app_t)) (allow openwave_app_t openwave_dma_heap_t (chr_file (open)))' > join.cil
joins() { compile "$half" "$extension" join.cil > joined; }
check "another domain can't join them" not joins
check "because of a neverallow rule" holds joined "neverallow check failed"

finish
