#!/bin/bash
# make-qa-webapp.sh ROOTFS URL NAME: installs a web application the way appd would, and prints its id
set -euo pipefail
(($# == 3)) || { echo "usage: make-qa-webapp.sh ROOTFS URL NAME" >&2; exit 2; }
rootfs=$1 url=$2 name=$3
[[ $url$name != *[\"\\[:cntrl:]]* ]] || { echo "make-qa-webapp.sh: no quotes, backslashes or control characters, please" >&2; exit 1; }
id=org.openwave.webapp.h$(printf %s "$url" | sha256sum | cut -d' ' -f1)
bundle=$rootfs/Applications/$id
umask 022
rm -rf "$bundle"
mkdir -p "$bundle"/{bin,sbin,lib,lib64,plugins,qml,resources/{images,sounds,fonts},share/{icons,translations,data}}
install -pm 755 "$rootfs/System/Applications/com.openwave.ocean/bin/ocean" "$bundle/bin/ocean"
install -pm 644 "$rootfs/usr/share/pixmaps/openwave-webapp.svg" "$bundle/resources/icon.svg"
cat > "$bundle/manifest.json" <<END
{
    "schemaVersion": 1,
    "id": "$id",
    "name": "$name",
    "version": "1.0",
    "runtime": "openwave-qt",
    "executable": "bin/ocean",
    "sandbox": {
        "enabled": true,
        "profile": "standard"
    },
    "permissions": [],
    "singleInstance": true,
    "acceptsPaths": false,
    "icon": "resources/icon.svg",
    "webApp": {
        "url": "$url"
    }
}
END
cat > "$bundle/Application.toml" <<END
schema = 1
id = "$id"
name = "$name"
version = "1.0"
kind = "application"
executable = "bin/ocean"
runtime = "openwave-qt"
icon = "resources/icon.svg"
single_instance = true
accepts_paths = false

[sandbox]
profile = "standard"

[permissions]
request = []

[web_app]
url = "$url"
END
echo "$id"
