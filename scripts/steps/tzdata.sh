#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

build_tzdata() (

source "$ROOT/env.sh" --build
TZDATA="$ROOT/third_party/tzdata-2026e"
ZONEINFO="$OPENWAVE_RUNTIME_STAGE/usr/share/zoneinfo"
ETC="$OPENWAVE_RUNTIME_STAGE/etc"
TIMEZONE="${OPENWAVE_TIMEZONE:-Europe/Istanbul}"

if [[ ! -f "$TZDATA/version" || "$(<"$TZDATA/version")" != 2026e ]]; then
    echo "Expected bundled IANA tzdata 2026e at $TZDATA" >&2
    exit 1
fi
if ! command -v zic >/dev/null 2>&1; then
    echo "The host zic build tool is required to compile portable TZif data" >&2
    exit 1
fi

install -d -m755 "$ZONEINFO" "$ETC" "$OPENWAVE_RUNTIME_STAGE/usr/share/licenses/tzdata"
(
    cd "$TZDATA"
    zic -d "$ZONEINFO" \
        africa antarctica asia australasia europe northamerica southamerica \
        etcetera factory backward
)

if [[ ! -f "$ZONEINFO/$TIMEZONE" ]]; then
    echo "Unknown timezone: $TIMEZONE" >&2
    exit 1
fi

install -m644 "$TZDATA"/{zone.tab,zone1970.tab,zonenow.tab,iso3166.tab} "$ZONEINFO/"
install -m644 "$TZDATA/LICENSE" "$OPENWAVE_RUNTIME_STAGE/usr/share/licenses/tzdata/LICENSE"
printf '%s\n' "$TIMEZONE" > "$ETC/timezone"
chmod 644 "$ETC/timezone"
ln -sfn "../usr/share/zoneinfo/$TIMEZONE" "$ETC/localtime"
echo "Installed IANA tzdata $(<"$TZDATA/version") with timezone $TIMEZONE"
)

build_tzdata "$@"
