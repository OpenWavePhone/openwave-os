# bus.sh: a private D-Bus for shell tests, and connections to it. They source it after target.sh.
#
# bus_address is the address of the bus. call, denied and the others keep what came back in $reply, and use $service, $path
# and $interface. Values are written like GVariant's text, with the type of all of them: call client Ask '(sb)' "('this', true)"
[[ -e bus ]] || compile bus gio-unix-2.0 "$root/scripts/tests/bus.c"

# start_bus [OPTION...]: the options of dbus-daemon, normally an empty session bus
start_bus()
{
    (($# > 0)) || set -- --session
    rm -f address
    dbus-daemon "$@" --nofork --print-address=7 7> address > bus.log 2>&1 &
    bus_daemon=$!
    for ((i = 0; i < 500; i++)); do
        [[ ! -s address ]] || { bus_address=$(< address); return 0; }
        sleep 0.01
    done
    echo "dbus-daemon doesn't start"; cat bus.log; exit 1
}
# start_client: the program that keeps the connections. Its process is $bus_client.
start_client()
{
    coproc BUS { exec ./bus; }
    bus_client=$BUS_PID
    exec {to_bus}>&"${BUS[1]}" {from_bus}<&"${BUS[0]}"
}
stop_bus()
{
    [[ -z ${bus_client:-} ]] || kill "$bus_client" 2> /dev/null || true
    [[ -z ${bus_daemon:-} ]] || kill "$bus_daemon" 2> /dev/null || true
}

ask() # COMMAND WORD...
{
    local IFS=$'\t' kind
    printf '%s\n' "$*" >&$to_bus
    IFS=' ' read -r -t 30 -u $from_bus kind reply || { kind=error reply="the client is gone"; }
    printf '%s %s\n' "$kind" "$reply"
    [[ $kind == ok ]]
}
connect() { ask open "$1" "${2:-$bus_address}"; } # NAME [ADDRESS]
disconnect() { ask close "$1"; }
call() { ask call "$1" "$service" "$path" "$interface" "${@:2}"; } # NAME METHOD [TYPE VALUES [FILE]]
answers() { call "${@:2}" && same "$reply" "$1"; }                  # ANSWER NAME METHOD...
denied() { ! call "${@:2}" && [[ $reply == *"$1"* ]]; }             # PART-OF-THE-ERROR NAME METHOD...
owned() # NAME SERVICE: whether somebody has this name
{
    ask call "$1" org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus NameHasOwner '(s)' "('$2',)" && [[ $reply == '(true,)' ]]
}
