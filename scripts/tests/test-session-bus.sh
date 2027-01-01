#!/bin/bash
# test-session-bus.sh: who may do what on the session bus, with the rules of the image. An app is somebody the rules don't name.
source "$(dirname "$0")/checks.sh"
source "$root/scripts/tests/target.sh"
source "$root/scripts/tests/bus.sh"
rules=$root/userspace/systemd/usr/share/dbus-1/session.d/openwave.conf
trap 'stop_bus; rm -rf "$work"' EXIT

# bus_with RULES [MORE]: a bus like dbus's own session.conf, which reads OpenWave's rules after its own. MORE is what this
# user may do on top, because a name needs an owner before the bus says who may talk to it, and all of them are one user here.
bus_with()
{
    stop_bus
    cat > session.conf <<END
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:tmpdir=/tmp</listen>
  <auth>EXTERNAL</auth>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
  <include>$1</include>
  <policy user="$(id -un)">${2:-}</policy>
</busconfig>
END
    start_bus --config-file="$work/session.conf"
    start_client
}
to() { ask call "$1" "$2" "${3:-/}" "$4" "${@:5}"; } # NAME SERVICE PATH INTERFACE METHOD [TYPE VALUES]
bus() { to "$1" org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus "${@:2}"; }
prompt() { to "$1" org.openwave.Prompt /org/openwave/Prompt org.openwave.Prompt1 "$2"; } # NAME METHOD
closed() { ! "$@" && [[ $reply == *AccessDenied* ]]; }
nobody_there() { ! "$@" && [[ $reply == *ServiceUnknown* || $reply == *NameHasNoOwner* ]]; } # the rules let it through

answered() { "$@" || [[ $reply == *UnknownMethod* ]]; } # it got there, whatever it said
others="org.freedesktop.systemd1 org.freedesktop.portal.Desktop org.freedesktop.impl.portal.Secret org.openwave.Wallpaper com.example.app"
ping() { to "$1" "$2" / org.freedesktop.DBus.Peer Ping; } # NAME SERVICE
# everybody: promptd, the other services and an app
everybody()
{
    connect promptd && bus promptd RequestName '(su)' "('org.openwave.Prompt', 0)" || return 1
    connect services || return 1
    for service in $others; do bus services RequestName '(su)' "('$service', 0)" || return 1; done
    connect app
}

# An app and the bus itself
bus_with "$rules"
check "an app gets in" connect app
check "every user may" holds "$rules" '<allow user="*"/>'
check "may look for promptd" nobody_there bus app GetNameOwner '(s)' "('org.openwave.Prompt',)"
check "may check who it is" bus app GetConnectionCredentials '(s)' "('org.freedesktop.DBus',)"
check "may wait for its answer" bus app AddMatch '(s)' "(\"type='signal',sender='org.openwave.Prompt'\",)"
for service in org.openwave.Prompt $others; do
    check "can't be $service" closed bus app RequestName '(su)' "('$service', 0)"
    check "can't start $service" closed bus app StartServiceByName '(su)' "('$service', 0)"
done
check "can't see who is there" closed bus app ListNames
check "can't change what services start with" closed bus app UpdateActivationEnvironment '(a{ss})' "({'LD_PRELOAD': 'x'},)"
check "can't listen in" closed to app org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus.Monitoring BecomeMonitor '(asu)' "(['type=\\'signal\\''], 0)"

# What an app may send
bus_with "$rules" '<allow own="*"/><allow send_destination="org.freedesktop.DBus"/><allow eavesdrop="true"/>
    <allow send_type="method_return"/><allow send_type="error"/>'
check "everybody is there" everybody
for method in Request GetResult Acknowledge Cancel; do check "may use promptd's $method" answered prompt app $method; done
for method in RegisterRenderer Next Respond RequestFor RequestForApplication Update; do check "but not $method" closed prompt app $method; done
check "only for prompts" closed to app org.openwave.Prompt /org/openwave/Prompt org.freedesktop.DBus.Properties GetAll '(s)' "('x',)"
for service in $others; do check "can't ask $service" closed ping app "$service"; done
check "can't reach another app" closed ping services :1.2

# What an app may hear
bus_with "$rules" '<allow own="*"/><allow send_destination="*"/><allow receive_type="method_return"/><allow receive_type="error"/>'
check "everybody is there again" everybody
check "hears promptd" ping promptd :1.2
check "and nobody else" closed ping services :1.2

# The session
sed "s/user=\"ocean\"/user=\"$(id -un)\"/" "$rules" > own.conf
bus_with "$work/own.conf"
check "the session gets in" connect shell
check "promptd too" connect promptd
for service in org.openwave.Prompt $others; do
    check "may be $service" bus promptd RequestName '(su)' "('$service', 0)"
done
check "sees who is there" bus shell ListNames
for service in $others; do check "may ask $service" ping shell "$service"; done
check "may ask promptd too" answered prompt shell Next

finish
