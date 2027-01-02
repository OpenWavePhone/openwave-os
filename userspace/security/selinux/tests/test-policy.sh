#!/bin/bash
# test-policy.sh: what the policy has to allow, and what it must never allow. policy-checks.sh explains the words.
source "$(dirname "$0")/policy-checks.sh"

has() { check "the policy has $1" holds "$policy" "$1"; }

# The system looks at Waydroid's mount helper and its loop devices before it starts them, and no more
may_not system waydroid_mount_exec file execute execute_no_trans entrypoint write append setattr
may_not system loop_control chr_file open read write ioctl
may system waydroid_mount_exec file read getattr
may system loop_control chr_file getattr

# LXC only passes through the root folder, and mounts there
only lxc default dir mounton search
only lxc default filesystem getattr remount unmount
none lxc default file lnk_file chr_file blk_file sock_file fifo_file

# LXC only passes through the folders of the system, and mounts there
only lxc runtime dir getattr mounton search
only lxc runtime filesystem getattr mount remount
only lxc runtime lnk_file read
only lxc runtime file getattr map open read

# LXC sets up /proc and /sys for the container
only lxc private dir search
none lxc private file lnk_file sock_file filesystem
only lxc proc dir mounton open read search
only lxc proc file open read
only lxc proc filesystem mount remount
only lxc sysfs dir getattr mounton search
only lxc sysfs file getattr open read
only lxc sysfs filesystem mount

# LXC only passes through /var/lib
may_not lxc state dir read open write create add_name remove_name setattr mounton relabelfrom relabelto
may_not lxc state file read open write create execute execute_no_trans append unlink setattr
may lxc state dir search

# LXC and its state
may_not lxc waydroid_state dir setattr relabelfrom relabelto mounton
may_not lxc run dir read open write create add_name remove_name setattr mounton
may_not lxc security filesystem mount remount unmount
may_not lxc security security load_policy setenforce setbool
may_not lxc proc file write create setattr
may lxc waydroid_state dir create
may lxc run dir getattr
may lxc security filesystem getattr

# LXC only passes through /run
may_not lxc run dir read open write create add_name remove_name setattr mounton relabelfrom relabelto
may_not lxc run file open read write create execute execute_no_trans append unlink setattr
may_not lxc run lnk_file read write create unlink
may lxc run dir search getattr

# LXC keeps its settings in memory files of its own, which never run
only lxc lxc_memfd memfd_file create getattr map read write
none lxc self memfd_file
none lxc not:lxc_memfd memfd_file
none not:lxc lxc_memfd memfd_file
may_not lxc self process execmem execstack execheap
may_not lxc self unix_stream_socket ioctl shutdown setattr
may lxc self unix_stream_socket connect
has '(typetransition openwave_lxc_t openwave_lxc_t memfd_file openwave_lxc_memfd_t)'

# LXC and Android stay apart
only lxc android process noatsecure rlimitinh siginh sigkill signal transition
only lxc android_system file execute getattr open read
none lxc android binder unix_stream_socket memfd_file file dir
none android lxc process process2 unix_stream_socket unix_dgram_socket memfd_file file dir binder
none android lxc_memfd memfd_file
none android lxc_run dir file sock_file
none android lxc_exec,lxc_start_exec file
may system lxc fd use
may system cgroup dir ioctl
may_not lxc android_system file execute_no_trans entrypoint write
may_not android lxc process transition dyntransition
may_not lxc android process dyntransition ptrace

# Only lxc-attach enters Android, and it runs its own memory file
only lxc_attach lxc_attach_memfd memfd_file create execute execute_no_trans getattr map open read setattr write
only lxc_attach self capability dac_override setgid setpcap sys_admin sys_chroot
none lxc_attach default file lnk_file chr_file blk_file filesystem
only lxc_attach default dir search
only lxc_attach runtime dir getattr search
only lxc_attach waydroid_state file getattr open read
only lxc_attach android process getattr noatsecure rlimitinh siginh sigkill signal signull transition
may_not system,lxc_attach self memfd_file execute execute_no_trans
none system,android lxc_attach_memfd memfd_file
may_not system,waydroid_manager android process transition dyntransition
none system android process2
may_not app lxc_attach_exec file execute execute_no_trans entrypoint
may_not openwave_native_service lxc_attach process transition
none android lxc_attach process
may_not lxc_attach self capability2 mac_admin mac_override
may_not lxc_attach openwave_all_types security load_policy setenforce setbool
has '(typetransition openwave_system_t openwave_lxc_attach_exec_t process openwave_lxc_attach_t)'
has '(typetransition openwave_lxc_attach_t openwave_lxc_attach_t memfd_file openwave_lxc_attach_memfd_t)'
check "lxc-attach has its own label" holds "$selinux/file_contexts" '/usr/bin/lxc\-attach system_u:object_r:openwave_lxc_attach_exec_t:s0'

# Waydroid's network script has its own rights, for its own files
may_not waydroid_manager self capability net_admin net_raw sys_admin
may_not waydroid_manager self unix_dgram_socket ioctl
may_not waydroid_net self capability sys_admin sys_boot sys_time
may_not waydroid_net network_sysctl,interface_sysctl,proc file write
may_not waydroid_net runtime file write create
may_not waydroid_net waydroid_state file write create execute
none waydroid_net waydroid_user,private file
may waydroid_net self capability net_admin
may waydroid_net self unix_dgram_socket ioctl
sealed waydroid_net self capability sys_admin
sealed app waydroid_net_exec file execute
sealed app waydroid_forwarding file write

# Waydroid's manager starts without the rights of an administrator
may_not waydroid_manager self capability sys_admin sys_boot sys_time
may_not waydroid_manager openwave_all_types security load_policy setenforce
may_not waydroid_manager runtime file write create unlink
may_not waydroid_manager waydroid_state,waydroid_user file execute
may_not waydroid_manager accounts file write create unlink rename
may_not waydroid_manager waydroid_snapshot file execute_no_trans entrypoint
may_not system self memfd_file execute
may system waydroid_manager process transition

# Waydroid's manager maps its callbacks, but can't start them as programs
may waydroid_manager waydroid_snapshot file execute
sealed waydroid_manager waydroid_snapshot file execute_no_trans entrypoint

# Waydroid's manager can't shut a file system down while it reads logs
refused '(allowx openwave_waydroid_manager_t openwave_runtime_t (ioctl file (0x587d)))'
refused '(allowx openwave_waydroid_manager_t openwave_service_run_t (ioctl file (0x587d)))'

# Binder is set up without opening other devices or those of applications
may_not system default,binderfs chr_file read write open ioctl
none app binder_control chr_file
may system binder_control chr_file ioctl
sealed app binderfs chr_file open

# Setting Waydroid up gives the container no rights
may_not waydroid_manager self capability sys_admin sys_boot
may_not appd openwave_waydroid_storage file write create execute
sealed app waydroid_user file read
sealed app waydroid_state dir write
may system waydroid_runtime dir create

# The shell takes the mouse pointers that applications draw
may shell app,settings,files memfd_file write

# What the policy refuses in any case
sealed app private file read
sealed app,appd security security load_policy
sealed appd security security setenforce
sealed app self capability sys_admin net_bind_service
sealed app interface_sysctl file write
sealed app system process transition
sealed power self capability sys_boot
sealed system runtime system firmware_load
sealed networkmanager firmware file write

# D-Bus passes files on without opening them, and the shell can't change what belongs to the user
may_not dbus user_data file open append create unlink rename setattr
may_not dbus app_data file open write append create
may_not shell user_data file write append create unlink rename setattr
may_not shell user_data dir write add_name remove_name create

# Downloads and installations
may dbus user_data file write
may portal user_data file create
may appd user_bundle file create
may app user_app_exec file entrypoint
may_not appd runtime,app_exec file write create unlink rename
may_not portal app_data file write create
may_not app user_bundle,user_app_exec file write create

# The portal and promptd see which program an application is, but can't trace it
may portal,promptd app lnk_file read
may portal,promptd app file read
may_not portal,promptd app file open write
may_not portal,promptd app process ptrace

# Uninstalling, and turning the phone off in Settings
may appd app_data dir rename
may_not settings system process signal sigkill

# Network passwords stay private, and the name servers can be read
sealed app networkmanager_state file read
may app dns_config file read

# appd reaches applications, but not Waydroid's helpers
may_not appd waydroid_mount,waydroid_net unix_stream_socket connectto
may appd app unix_stream_socket connectto

# Only the mount helper mounts for Waydroid
may_not waydroid_mount openwave_all_types security load_policy setenforce
may_not waydroid_mount default filesystem mount remount unmount
may_not app waydroid_mount_exec file execute entrypoint execute_no_trans
none waydroid_mount self capability2
may_not waydroid_mount android process transition dyntransition
only waydroid_mount self capability dac_override dac_read_search sys_admin
only waydroid_mount default filesystem getattr relabelfrom
none waydroid_mount unlabeled filesystem
only waydroid_mount android_system filesystem getattr mount relabelfrom relabelto unmount
may_not not:waydroid_manager waydroid_mount process transition dyntransition
may_not not:waydroid_manager,waydroid_mount waydroid_mount_exec file execute execute_no_trans entrypoint
sealed waydroid_mount default filesystem mount remount unmount
sealed waydroid_mount self capability sys_module net_admin
sealed waydroid_mount private security setenforce
sealed app waydroid_mount_exec file execute
sealed waydroid_mount android_system file execute_no_trans
may waydroid_manager waydroid_mount_exec file execute

# Waydroid's manager can't mount anything
may_not waydroid_manager self capability sys_admin
may_not waydroid_manager openwave_all_types filesystem mount remount unmount relabelfrom relabelto
may_not waydroid_manager openwave_all_types dir mounton
may_not waydroid_manager openwave_all_types file mounton
none waydroid_manager loop_control chr_file
none waydroid_manager loop_block blk_file
may_not waydroid_manager openwave_android_image file execute execute_no_trans map write
sealed waydroid_manager self capability sys_admin
sealed waydroid_manager default,android_system filesystem mount
sealed waydroid_manager waydroid_state dir mounton
sealed waydroid_manager loop_control chr_file open

# Android has network settings of its own, and can't change forwarding
only android interface_sysctl file getattr open read write
only android waydroid_forwarding file write
none android waydroid_bridge_sysctl file

# Android's DHCP needs a packet socket, and applications get none
only android self packet_socket bind create getopt read setopt write
none app self packet_socket

# Android's sockets are its own
only android self icmp_socket bind connect create getattr getopt read setopt write
none android app,appd,system tcp_socket

# Applications can only play sound, through PipeWire
only app pipewire_runtime sock_file getattr write
only app pipewire unix_stream_socket connectto
none app sound_device chr_file
only app pipewire fd use
only app pipewire memfd_file getattr map read write
only appd self user_namespace create
only appd self cap_userns sys_admin sys_ptrace
sealed app pipewire_runtime sock_file unlink

# audiod plays through PipeWire, and it alone keeps the added ringtones
only audio self memfd_file create getattr map read write
only audio pipewire memfd_file getattr map read write
only audio pipewire fd use
none audio sound_device chr_file
only audio sound_data file create getattr map open read rename setattr unlink write
none audio user_data,system_data file
none app,settings,shell sound_data dir file
sealed app sound_data file read
sealed app sound_data dir search

# Only loggerd writes the logs, and only appd and the system can send to it
only appd,system logger unix_dgram_socket sendto
only appd,system logger_runtime sock_file getattr write
none app,shell logger unix_dgram_socket
none app,appd log file
only logger log file append create getattr open read rename unlink
only system log file getattr open read setattr
none logger service_run sock_file
sealed app logger unix_dgram_socket sendto

# The diagnostic bridge only passes on to the shell behind it
none diagnostics log file dir
only diagnostics diagnostics_device chr_file getattr open read write
only diagnostics device dir search
none diagnostics device chr_file
none diagnostics logger unix_dgram_socket
none diagnostics logger_runtime sock_file
none diagnostics self tcp_socket capability
only diagnostics self unix_stream_socket connect create getattr read write
only diagnostics diagshell unix_stream_socket connectto
only diagnostics diagshell_runtime sock_file write
none diagnostics dbus,appd unix_stream_socket
none appd diagnostics file process
none app diagnostics_device chr_file
only system diagnostics_device chr_file getattr relabelto
only udev diagnostics_device chr_file getattr setattr

# The diagnostic shell can't reach applications, the user's files or the network
none diagshell app_data,user_data,user_bundle,user_app_exec,app_exec,runtime,private file dir lnk_file sock_file
none diagshell self capability tcp_socket udp_socket file dir lnk_file
none diagshell run file sock_file
none diagshell log,proc,sysfs file dir lnk_file
only diagshell system unix_stream_socket getattr getopt read shutdown write
sealed diagshell app_data,log,proc,sysfs file read
sealed diagshell user_data dir read
sealed diagshell user_bundle file execute
sealed diagshell self tcp_socket create
sealed diagshell run sock_file write
sealed diagnostics self process fork
sealed diagnostics log file read
sealed app diagnostics_device chr_file read

# In the diagnostic shell, only loggerctl reads the logs
only diaglogs log file getattr open read
only diaglogs log dir getattr open read search
only diagshell diaglogs process sigkill signal signull sigstop transition
only diagshell diaglogs process2 nnp_transition
none app diaglogs process
none diaglogs app_data,user_data,user_bundle,app_exec,private,proc,sysfs file lnk_file sock_file
none diaglogs self capability tcp_socket udp_socket
none diaglogs logger unix_dgram_socket
sealed diaglogs log file write
sealed diaglogs user_data file read
sealed diaglogs self tcp_socket create

# In the diagnostic shell, only halfctl opens a socket, and not to D-Bus
only diaghalf self unix_stream_socket connect create getattr read write
only diagshell diaghalf process sigkill signal signull sigstop transition
only diagshell diaghalf process2 nnp_transition
none app diaghalf process
none diaghalf dbus,system,appd,diagshell unix_stream_socket
none diaghalf log,app_data,user_data,user_bundle,app_exec,private,proc,sysfs file lnk_file sock_file
none diaghalf self capability tcp_socket udp_socket process
sealed diagshell self unix_stream_socket connect
sealed diaghalf dbus unix_stream_socket connectto
sealed diaghalf log file read
sealed diaghalf self process fork
sealed diaghalf self tcp_socket create

# Bluetooth and the kernel's log
only bluetooth self bluetooth_socket accept bind connect create getattr getopt ioctl listen read setopt shutdown write
only bluetooth state dir getattr search
none bluetooth state file
only logger kmsg_device chr_file getattr open read
none logger device chr_file
none app kmsg_device chr_file
only xdg_portal user_data dir getattr search
none xdg_portal user_data file
only wireplumber shell_state dir getattr search
none wireplumber shell_state file
only dbus bluetooth bluetooth_socket read write
none app bluetooth bluetooth_socket
sealed logger kmsg_device chr_file write

# Android's network script can stop its dnsmasq
only waydroid_net self capability chown kill net_admin net_bind_service net_raw setgid setpcap setuid

# The trash helper only moves files, and only appd starts it
only trash user_data dir add_name create getattr open read remove_name search write
only trash user_data file create getattr open read rename setattr unlink write
only trash android_share dir add_name getattr open read remove_name search write
only trash android_share file create getattr open read setattr unlink write
none trash user_data lnk_file sock_file fifo_file
none app trash dir file unix_stream_socket fd process
may appd trash process transition

# The Unarchiver only creates and writes files
only unarchiver user_data dir add_name create getattr open read remove_name search write
only unarchiver user_data file create getattr open read setattr unlink write
none unarchiver user_data lnk_file sock_file fifo_file
only unarchiver app_data file read write
none unarchiver android_share dir file lnk_file
none app unarchiver dir file lnk_file unix_stream_socket fd process
may_not unarchiver user_data dir rename rmdir reparent
may_not unarchiver user_data file rename link

# Only Android and Files reach Android's shared storage
only android android_share dir add_name create getattr ioctl mounton open read remove_name rename reparent rmdir search \
    setattr watch write
only android android_share file append create getattr ioctl lock map open read rename setattr unlink write
only android android_share lnk_file getattr read unlink
none android user_data file
only app,portal android_share dir getattr open read search
only app android_share file getattr map open read
none app,appd,portal,shell,settings,dbus,waydroid_apps,waydroid_manager,lxc android_share lnk_file
only appd android_share dir getattr
none appd,waydroid_apps,waydroid_manager,lxc android_share file
only portal android_share file getattr open read
only shell,settings android_share file getattr read
none shell,settings,dbus,waydroid_apps,waydroid_manager,lxc android_share dir
only dbus android_share file read
only system android_share dir create getattr mounton open read relabelfrom relabelto remove_name rmdir search setattr write
only system android_share file getattr relabelfrom relabelto setattr unlink
sealed android android_share file execute
sealed android android_share lnk_file create
sealed android android_share chr_file create
sealed system android_share file read write

# Applications load the libraries of installed applications, but never change or start them
only app user_shared_lib file execute getattr map open read watch
sealed app user_shared_lib file write append create unlink rename setattr relabelto relabelfrom
sealed appdeploy user_shared_lib file execute

# Settings reads the wallpaper and theme, but never changes them
only settings,shell wallpaper_state file getattr map open read
only settings wallpaper_state dir getattr open read search
none app,files wallpaper_state file dir
may_not settings wallpaper_state file write
may_not settings wallpaper_state file append
may_not settings wallpaper_state file create
may_not settings wallpaper_state file unlink
may_not settings wallpaper_state file rename
may_not settings wallpaper_state file setattr

# Only appd writes the folder of private settings
only appd shell_state file create getattr open read rename setattr unlink write
only appd shell_state dir add_name getattr open read remove_name search write
may_not settings,app,files,xdg_portal shell_state file write
may_not settings,app,files,xdg_portal shell_state file create
may_not settings,app,files,xdg_portal shell_state file unlink
may_not settings,app,files,xdg_portal shell_state file rename

# Only Android changes the attributes of /proc/cmdline
only android proc_cmdline file getattr open read setattr
only android proc file getattr open read
only lxc proc_cmdline file open read
may_not lxc,app,settings,files,system,waydroid_manager,waydroid_net proc_cmdline file write
may_not lxc,app,settings,files,system,waydroid_manager,waydroid_net proc_cmdline file append
may_not lxc,app,settings,files,system,waydroid_manager,waydroid_net proc_cmdline file setattr
may_not android proc_cmdline file write append create unlink rename

# Only Android sets the trigger for memory pressure
only android proc_pressure_memory file getattr open read write
only lxc proc_pressure_memory file open read
may_not lxc,app,settings,files,system,waydroid_manager,waydroid_net proc_pressure_memory file write
may_not lxc,app,settings,files,system,waydroid_manager,waydroid_net proc_pressure_memory file append
may_not lxc,app,settings,files,system,waydroid_manager,waydroid_net proc_pressure_memory file setattr
may_not android proc_pressure_memory file append create unlink rename setattr

# Android mounts over the files of its image, but never changes them
only android android_system file entrypoint execute execute_no_trans getattr lock map mounton open read
may_not app,settings,files,system,waydroid_manager,waydroid_net android_system file mounton
may_not android android_system file write append create unlink rename setattr

# Android uses the GPU, but can't set it up
only android gpu chr_file getattr ioctl map open read write
none android gpu dir file lnk_file sock_file
may_not android gpu chr_file setattr append create unlink rename link
may_not waydroid_manager,waydroid_net,lxc gpu chr_file read
may_not waydroid_manager,waydroid_net,lxc gpu chr_file write
may_not waydroid_manager,waydroid_net,lxc gpu chr_file open
may_not waydroid_manager,waydroid_net,lxc gpu chr_file ioctl
may_not waydroid_manager,waydroid_net,lxc gpu chr_file map

# Only appd starts appdeploy, and appdeploy can't run anything from a package
only appd appdeploy_exec file execute getattr map open read
only appdeploy appdeploy_exec file entrypoint execute getattr map open read
none app,shell,android,waydroid_apps appdeploy_exec file
sealed appdeploy user_bundle,user_app_exec,user_shared_lib,package_system,appdeploy_state,appdeploy_package,appdeploy_key file \
    execute
sealed appdeploy default process transition

# appdeploy only writes where packages go, and its own state
only appdeploy appdeploy_key,appdeploy_package file getattr open read
only appdeploy appdeploy_key,user_data dir getattr open read search
may_not appdeploy \
    runtime,shared_lib,elf_loader,security,label_config,app_exec,private,default,device,proc,waydroid_state,android_share,permission_state,appd_state \
    file write append create unlink rename setattr relabelto
may_not appdeploy \
    runtime,shared_lib,elf_loader,security,label_config,app_exec,private,default,device,proc,waydroid_state,android_share,permission_state,appd_state \
    dir write add_name remove_name create rmdir rename
only appdeploy user_bundle,user_app_exec,package_system file append create getattr ioctl link lock map open read relabelfrom \
    relabelto rename setattr unlink write
only appdeploy self capability chown dac_override dac_read_search fowner fsetid
none appdeploy user_data file lnk_file
may_not app,appd,shell,android,appdeploy appdeploy_key file write append create unlink rename setattr
sealed app package_system file write

# appdeploy gets packages as memory files, and has its lock in /run
only appdeploy default dir getattr open read search
none appdeploy default,run file
only appdeploy run dir add_name getattr search write
none appdeploy run lnk_file sock_file
only dbus,appd,appdeploy system memfd_file getattr read
sealed appdeploy system memfd_file write execute
only app,waydroid_manager package_system dir getattr search
none app,waydroid_manager package_system file

# The SysRq trigger is only there to be mounted over
only lxc,android,system sysrq file getattr mounton
none app,appd,waydroid_manager sysrq file
sealed system sysrq file write

# Who moves processes into the cgroup of applications
only lxc_attach,lxc app_cgroup_control file write
none app,android,waydroid_apps app_cgroup_control file

# The files of the overlay can be mapped, but never run
at_most waydroid_mount waydroid_state file create getattr map open read rename unlink write
may waydroid_mount waydroid_state file map
sealed waydroid_mount waydroid_state file execute

# /dev/fuse is only labelled on the host
only system fuse_device chr_file getattr relabelto setattr
only udev fuse_device chr_file getattr
only android fuse_device chr_file getattr ioctl open read write
none waydroid_manager,lxc,app fuse_device chr_file

# Android's FUSE storage has the same rights as its shared storage
only android android_fuse filesystem getattr mount unmount
only android android_fuse,android_share dir add_name create getattr ioctl mounton open read remove_name rename reparent rmdir \
    search setattr watch write
only android android_fuse,android_share file append create getattr ioctl lock map open read rename setattr unlink write
only android android_fuse,android_share lnk_file getattr read unlink
none system,waydroid_manager,lxc,app,files android_fuse dir file lnk_file
at_most system,waydroid_manager,lxc,app,files android_fuse filesystem getattr
sealed android android_fuse file execute

# Nobody on the host opens the DMA heap
only system dma_heap chr_file getattr relabelto
only android,udev dma_heap chr_file getattr
none waydroid_manager,lxc,app dma_heap chr_file
sealed android dma_heap chr_file open

# Only Android and the helper for its applications talk over Binder
only waydroid_apps android binder call transfer
only android waydroid_apps binder call transfer
none appd android binder
none waydroid_apps waydroid_manager binder
none waydroid_apps android process
sealed appd android binder call
sealed waydroid_apps waydroid_user file write

# The mount helper needs three ioctls of loop devices
only waydroid_mount loop_control chr_file ioctl open read write
only waydroid_mount loop_block blk_file ioctl open read write
correct '(neverallowx openwave_waydroid_mount_t openwave_loop_control_t (ioctl chr_file (not (0x4c82))))'
correct '(neverallowx openwave_waydroid_mount_t openwave_loop_block_t (ioctl blk_file (not (0x4c0a 0x4c01))))'
refused '(allowx openwave_waydroid_mount_t openwave_loop_control_t (ioctl chr_file (0x4c81)))'
refused '(allowx openwave_waydroid_mount_t openwave_loop_block_t (ioctl blk_file (0x4c04)))'

# Android writes only its own copy of the properties
only android android_prop file getattr open read write
only android,waydroid_mount waydroid_shared file getattr open read
only waydroid_mount android_prop file create getattr open read write
only waydroid_mount android_prop dir add_name search write
only waydroid_mount android_prop filesystem getattr mount relabelfrom relabelto unmount
only waydroid_mount runtime filesystem relabelfrom
may_not not:waydroid_mount android_prop filesystem relabelto mount remount unmount
only waydroid_manager android_prop file getattr
may_not not:waydroid_mount,android android_prop file write append create setattr unlink rename relabelto
sealed android waydroid_shared file write
sealed android android_prop file execute
sealed waydroid_net android_prop file write
sealed android android_prop filesystem relabelto
sealed waydroid_mount runtime filesystem mount

# Nobody confined writes the loader or the shared libraries
may_not app elf_loader file write append create setattr unlink rename
may_not lxc,waydroid_manager shared_lib file write append create setattr unlink rename
sealed app elf_loader file write entrypoint
sealed appd shared_lib file setattr
sealed lxc shared_lib file write execute_no_trans
sealed waydroid_manager elf_loader file append
sealed waydroid_net shared_lib file relabelto
# Android's files have labels of their own
has '(genfscon erofs / (system_u object_r openwave_android_system_t ((s0) (s0))))'
has '(genfscon overlay / (system_u object_r openwave_android_system_t ((s0) (s0))))'
for class in file dir chr_file; do
    has "(typetransition openwave_android_tmpfs_creator openwave_runtime_t $class openwave_android_tmpfs_t)"
done
check "the kernel's name for files without a label" holds "$selinux/kernel-policy.c" '!strcmp(name, "unlabeled")'
check "is OpenWave's own" holds "$selinux/kernel-policy.c" '"openwave_unlabeled_t"'
check "Android starts in the domain that the policy has for it" \
    holds "$root/userspace/waydroid/prepare_apparmor_free.py" "'system_u:system_r:openwave_android_t:s0'"
check "no domain is permissive" lacks "$policy" typepermissive

# Only LXC starts Android
may lxc android process transition
may lxc self process setexec
may lxc android process2 nnp_transition
may android android_system file entrypoint
may_not app,openwave_native_service,waydroid_manager,waydroid_net android process transition dyntransition
may_not android lxc,system,waydroid_manager process transition dyntransition
may_not android default,runtime file entrypoint
has '(type openwave_android_t)'
has '(roletype system_r openwave_android_t)'

# Android can't change or run anything of the host
may_not android default,runtime file execute execute_no_trans entrypoint write append create unlink rename setattr
may_not android default,runtime dir write add_name remove_name create rmdir
none android elf_loader,shared_lib,app_data,user_data,private,state,waydroid_state,lxc_run,accounts file
may_not android openwave_android_image file write append create unlink rename setattr

# Android can't change the policy, load modules or read the kernel's log
may_not android openwave_all_types security load_policy setenforce setbool
may_not android security,selinux_enforce file write append
may_not android system system syslog_read syslog_mod syslog_console module_load module_request
may_not android self capability sys_module sys_boot sys_rawio
may_not android self capability2 mac_admin mac_override
may_not android openwave_all_types process ptrace

# Android opens only the devices that are named here
may_not android device chr_file read write open ioctl map append setattr create unlink rename link
none android device,loop_block blk_file
none android loop_control,binder_control,input chr_file
may android binderfs chr_file ioctl
may android self binder set_context_mgr

# Android's sound and picture go through the shared sockets only
none android pipewire_runtime,dbus_runtime sock_file
may_not android dbus,appd,app unix_stream_socket connectto
may android pulse_runtime sock_file write
may android pipewire,shell unix_stream_socket connectto

# LXC and Waydroid's manager can't run programs of Android or of the host
may_not lxc runtime file execute execute_no_trans
may_not lxc openwave_android_image file execute_no_trans entrypoint write
may_not lxc self capability sys_module sys_boot sys_rawio
may_not waydroid_manager openwave_android_image file execute_no_trans entrypoint write append create
may_not waydroid_manager gpu chr_file setattr write

# Android writes to the loop and misc devices in /sys, and nowhere else there
may_not android sysfs file write append create setattr
may_not android sysfs dir write add_name create
may_not app sysfs_android_device file write append
may android sysfs_android_device file write
has '(genfscon sysfs /devices/virtual/block (system_u object_r openwave_sysfs_android_device_t ((s0) (s0))))'
has '(genfscon sysfs /devices/virtual/misc (system_u object_r openwave_sysfs_android_device_t ((s0) (s0))))'
check "only these two parts of /sys have that label" same "$(grep -c 'object_r openwave_sysfs_android_device_t' "$policy")" 2
# Who can read /sys has the same right there. The diagnostic bridge doesn't need these devices.
readers() { tr -s ' \n' ' ' < "$policy" | grep -oE "\(allow \w+ $1 \((dir|file|lnk_file) " | sed "s/ $1//" | sort -u; }
readers openwave_sysfs_t | grep -vE ' openwave_(android|diagnostics)_t ' > readers
check "some can read /sys" test -s readers
check "and these devices too" same "$(comm -23 readers <(readers openwave_sysfs_android_device_t))" ""

# Applications get nothing from Android
none app android process
none app android binder
may_not app openwave_android_image file execute execute_no_trans entrypoint
none app android_tmpfs file
none app waydroid_shared file
none app pulse_runtime sock_file

# Android's web engine may make memory executable
may_not android self process execstack execheap
may_not android waydroid_user file execute_no_trans entrypoint
may_not android default file execute execute_no_trans entrypoint
may android self process execmem
may_not lxc,waydroid_manager,android_install self process execmem

# Android's installer can't change the host or the user's documents
may_not android_install user_data,runtime file write append create unlink rename
may_not files android_install process transition dyntransition
may_not android_install security security load_policy setenforce
may_not android android_install_data file write append unlink rename
may android_install files fd use
may android_install android_install_data file create write
may android_install android binder call
may android_install appd fifo_file read

# Applications can't change which application opens what
sealed app user_config file write create
sealed app user_config dir add_name
sealed android user_config file read

# Only appd writes the folder with these settings
may_not appd user_config file execute
may_not appdeploy user_config file read write append create unlink rename setattr
may_not settings,files user_config file write append create unlink rename

# appd writes the desktop entries for Android's applications, and nobody confined does
may_not android appd_state file write append create unlink rename setattr
may_not android,app appd_state dir write add_name remove_name create
may appd appd_state file create write unlink rename
may appd appd_state dir create add_name remove_name write

# Only the camera service uses a camera. Applications get its pictures, and the service that saves them runs no other programs.
sealed app camera_device chr_file open read write ioctl map getattr
may_not not:camera,udev camera_device chr_file open read write ioctl map append
only camera camera_device chr_file read write open getattr ioctl map
may_not camera user_data file execute execute_no_trans entrypoint
may_not camera system,appd,shell process transition dyntransition

# Only the contacts service opens the contacts. Applications ask it, and get photos and vCards in memory.
sealed app contacts_data dir search read open getattr
sealed app contacts_data file read open getattr write map
may_not not:contacts,system contacts_data dir search read open getattr write add_name remove_name
may_not not:contacts contacts_data file read open getattr write append create unlink rename link map
only system contacts_data dir search read open getattr create setattr
only contacts contacts_data file read open getattr create write append setattr unlink rename link lock map
only contacts user_data dir search getattr
none contacts user_data,app_data file
only contacts app memfd_file read write getattr
may app contacts memfd_file read getattr
# The shell gets the photo of who is calling.
may shell contacts fd use
only shell contacts memfd_file read write getattr
may_not contacts system,appd,shell process transition dyntransition

# Files hands a package to appdeploy as an open file, and nothing more
may_not appdeploy user_data file read getattr write append create unlink rename setattr execute
may_not files appdeploy process transition dyntransition
may_not files appdeploy_state,appdeploy_package file write append create unlink rename
may dbus,appd files fd use
may appd self memfd_file create
may appdeploy appd memfd_file read

# appd pushes the memory of sleeping applications out. The applications themselves can't
may appd self capability sys_nice
may_not app,settings,files self capability sys_nice

# Copy and paste goes through Ocean. The applications don't write into each other's pipes
may shell app,settings,files fd use
only shell app,settings,files fifo_file write getattr
may app,settings,files shell fd use
may app,settings,files shell fifo_file write getattr
none settings,files app fifo_file
none shell,app,settings,files unarchiver fifo_file

judge

# inspect-qa-policy looks at the finished policy once more, and has to find what is wrong in these two
inspect()
{
    compile "${@:2}" > report && not "$build/inspect-qa-policy" policy.out > "$1" && holds "$1" "QA_POLICY FAIL"
}
echo '(allow openwave_native_service openwave_runtime_t (file (write)))' > more.cil
check "a service that can write to the system" inspect found more.cil
sed -Ez 's/\(allow openwave_dynamic_link_client openwave_elf_loader_t\s+\(file \([^)]*\)\)\)//' "$policy" > less.cil
check "one rule less" not cmp -s "$policy" less.cil
policy=less.cil
check "programs that can't use the loader" inspect found

finish
