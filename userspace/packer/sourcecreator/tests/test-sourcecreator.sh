#!/bin/bash
# test-sourcecreator.sh: makes projects with sourcecreator and sourcecreator-ow and looks at them
source "$(dirname "$0")/../../../../scripts/tests/checks.sh"
unset OPENWAVE_BLUEPRINTS
tool=$root/userspace/packer/sourcecreator/sourcecreator

# make TEMPLATE FOLDER [OPTIONS]: a new project, in place of one with the same name
make() { rm -rf "$2" && "$tool" --template="$1" --directory="$2" "${@:3}"; }
team() { rm -rf "$2" && "$tool-ow" --template="$1" --directory="$2" "${@:3}"; }
wrong() { refuses "$1" make QtQuick Refused "${@:2}" && absent Refused; }
team_wrong() { refuses "$1" team "$2" Refused "${@:3}" && absent Refused; }
complete() { ! grep -rnE '@[A-Za-z_]+@|@@' "$1"; }  # no @name@ and no @@line is left
files_of() { (cd "$1" && find . -type f | sed 's,^\./,,' | LC_ALL=C sort | paste -sd' '); }
valid_json() { ! command -v jq || jq -e "${2:-.}" "$1"; }

# An application
make QtQuick Persian --project-name="Authentic Persian" --project-id=org.example.authopersiano --project-version=2.1.0 \
    --project-executable=authentic > said
check "the files of an application" same "$(files_of Persian)" \
    "Application.toml CMakeLists.txt include/Main.hpp share/icons/icon.svg src/Main.cpp src/Main.qml"
for line in 'id = "org.example.authopersiano"' 'name = "Authentic Persian"' 'version = "2.1.0"' 'executable = "bin/authentic"'; do
    check "Application.toml has $line" grep -qxF "$line" Persian/Application.toml
done
check "its CMakeLists.txt" holds Persian/CMakeLists.txt "qt_add_executable(authentic"
check "its module" holds Persian/src/Main.cpp 'loadFromModule("AuthenticPersian", "Main")'
check "no libraries of its own" absent Persian/libs
check "none in CMakeLists.txt" lacks Persian/CMakeLists.txt add_subdirectory
check "none in Main.cpp" lacks Persian/src/Main.cpp describe
check "nothing is left to fill in" complete Persian

make QtQuick "AuthoPersiano" > said
for line in 'id = "com.example.authopersiano"' 'name = "AuthoPersiano"' 'version = "0.1.0"' 'executable = "bin/authopersiano"'; do
    check "$line comes from the folder's name" grep -qxF "$line" AuthoPersiano/Application.toml
done
make QtQuick Tool --project-executable=bin/tool > said
check "the executable with bin/ in front" grep -qxF 'executable = "bin/tool"' Tool/Application.toml
make QtQuick Umlaut --project-name='Ä & B $HOME `id` *' > said
check "a name with special characters" grep -qxF 'name = "Ä & B $HOME `id` *"' Umlaut/Application.toml
check "the manifest of an application" "$root/scripts/openwave-tool" bundle-manifest Persian/Application.toml manifest.json
check "has the id" holds manifest.json org.example.authopersiano

# Its libraries
make QtQuick AuthoPersiano --extra-libs=core,net_work > said
check "the files of two libraries" same "$(files_of AuthoPersiano/libs)" "core/CMakeLists.txt core/include/core/core.hpp \
core/src/core.cpp net_work/CMakeLists.txt net_work/include/net_work/net_work.hpp net_work/src/net_work.cpp"
check "a library is added" holds AuthoPersiano/CMakeLists.txt "add_subdirectory(libs/core)"
check "a library is linked" holds AuthoPersiano/CMakeLists.txt "target_link_libraries(authopersiano PRIVATE net_work)"
check "a library is used" holds AuthoPersiano/src/Main.cpp "core::describe()"
check "a library is installed" holds AuthoPersiano/libs/core/CMakeLists.txt /Applications/com.example.authopersiano/lib64
check "nothing is left to fill in with libraries" complete AuthoPersiano
make QtQuick Bare --extra-libs > said
check "--extra-libs alone" test -f Bare/libs/support/src/support.cpp

# What it refuses
check "an id without dots" wrong "is not an application id" --project-id=nodots
check "an id of the system" wrong "reserved for the system" --project-id=com.openwave.mine
check "an id of web applications" wrong "reserved for the system" --project-id=org.openwave.webapp.x
check "a wrong version" wrong --project-version --project-version=1.0-beta
check "a blank in the executable" wrong --project-executable "--project-executable=Has Space"
check "a path as the executable" wrong --project-executable --project-executable=../x
check "a quote in the name" wrong --project-name '--project-name=a"b'
check "a name that is too long" wrong --project-name "--project-name=$(printf 'x%.0s' {1..65})"
check "a wrong library" wrong "extra library \"Bad-Name\"" --extra-libs=Bad-Name
check "the same library twice" wrong "listed twice" --extra-libs=a,a
check "a library named like the executable" wrong "name of the executable" --extra-libs=refused
check "no library" wrong "at least one library" --extra-libs=,
check "two mistakes at once" wrong "extra library" --project-version=x --extra-libs=A
check "the other one is told too" holds errors --project-version
check "an unknown template" refuses "no blueprint" make Nope x
check "a template with a path" refuses "invalid template" make ../QtQuick x
check "no template" refuses "are required" "$tool" --directory=x
check "no folder" refuses "are required" "$tool" --template=QtQuick
check "an unknown option" refuses "no option --colour" "$tool" --colour=red
put Busy/keep.txt mine
check "a folder that is not empty" refuses "not empty" "$tool" --template=QtQuick --directory=Busy
check "is left as it was" same "$(files_of Busy) $(< Busy/keep.txt)" "keep.txt mine"
mkdir Empty
check "an empty folder" "$tool" --template=QtQuick --directory=Empty
check "--dry-run" says src/Main.qml make QtQuick Dry --dry-run
check "--dry-run makes nothing" absent Dry
for name in QtQuick Applet SettingsModule; do
    check "--list-templates has $name" says "$name" "$tool" --list-templates
    check "--help has $name" says "$name" "$tool" --help
done

# Blueprints
blueprint() { put t.blueprint $'[blueprint]\nformat = 1\nname = "T"\n'"$1"; }
draw() { rm -rf Drawn && "$tool" --blueprint=t.blueprint --directory=Drawn "$@"; }
blueprint $'[[file]]\npath = "out.txt"\ncontent = \'\'\'\n@@if extra_libs\nlibs:\n@@for lib in extra_libs\n- @lib@ (@lib_class@)\n@@endfor\n@@else\nnone\n@@endif\n\'\'\'\n'
draw --extra-libs=my_lib,b > said
check "a condition and a loop" same "$(< Drawn/out.txt)" $'libs:\n- my_lib (MyLib)\n- b (B)'
draw > said
check "the other side of the condition" same "$(< Drawn/out.txt)" none
blueprint $'[[file]]\nforeach = "extra_libs"\npath = "@lib@"\ncontent = """\n@@for lib in extra_libs\n@@if system_bundle\n@@nothing\n@@else\n@lib@\n@@endif\n@@endfor\nin @lib@ \\u00e4\\\n   \\"\n"""\n'
check "an unknown directive, even where the text isn't used" refuses 'unknown directive "@@nothing"' draw --extra-libs=a,b
sed -i 's/@@nothing/@nothing@/' t.blueprint
draw --extra-libs=a,b > said
check "a loop in a file for every library" same "$(< Drawn/b)" $'a\nb\nin b ä"'
while IFS='|' read -r text message; do
    blueprint "$(printf "$text")"$'\n'
    check "a blueprint that $message" refuses "$message" draw
    check "makes nothing when it $message" absent Drawn
done <<'END'
[[file]]\npath = "a"\ncontent = "@nope@"|uses an unknown variable "nope"
[[file]]\npath = "../a"\ncontent = "x"|path escapes the project directory
[[file]]\npath = "/abs"\ncontent = "x"|path escapes the project directory
[[file]]\npath = "a"\ncontent = "x"\n[[file]]\npath = "a"\ncontent = "y"|writes a twice
[[file]]\npath = "a"\ncontent = '''\n@@if extra_libs\nx'''|@@if without @@endif
[[file]]\npath = "a"\ncontent = '''\n@@for l in extra_libs\nx'''|@@for without @@endfor
[[file]]\npath = "a"\ncontent = "@@bogus"|unknown directive
[[file]]\npath = "a"|every [[file]] needs a string "path" and "content"
[[file]]\npath = "a"\ncontent = "x"\ncolour = "red"|every [[file]] needs a string "path" and "content"
[[file]]\npath = "a"\ncontent = "x|line 6: a text without an end
|lists no files
END
put t.blueprint $'[blueprint]\nformat = 2\n[[file]]\npath="a"\ncontent="x"\n'
check "a later format" refuses "unsupported blueprint format 2" draw

# An applet
for name in "Torch Light" "Wi-Fi Helper" Ten; do
    make Applet Applet --project-name="$name" > said
    check "how to install the applet $name" grep -qE '^cp -r \..*/[A-Za-z][A-Za-z0-9_]{0,63}$' Applet/README.md
done
make Applet Applet --project-name="Torch Light" > said
check "the files of an applet" same "$(files_of Applet)" "MainApplet.qml README.md applet.desktop icon.svg"
check "the first line of its entry" same "$(head -n 1 Applet/applet.desktop)" "[Desktop Entry]"
for line in Type=X-OpenWave-Applet "Name=Torch Light" X-OpenWave-Applet-ApiVersion=1 Icon=icon.svg; do
    check "applet.desktop has $line" grep -qxF "$line" Applet/applet.desktop
done
check "no page in Settings" lacks Applet/applet.desktop X-OpenWave-Applet-Settings
for part in 'import OpenWave.QuickMenu as Applets' 'Applets.Applet {' 'qsTr("Torch Light")'; do
    check "MainApplet.qml has $part" holds Applet/MainApplet.qml "$part"
done
check "no comments in MainApplet.qml" lacks Applet/MainApplet.qml //
check "nothing is left to fill in in an applet" complete Applet

# A module for Settings
make SettingsModule Module --project-name="Power Tools" --project-id=org.Example.PowerTools > said
check "the id in lower case" grep -qE '"id": *"org.example.powertools"' Module/module.json
check "module.json" valid_json Module/module.json '.apiVersion == 1 and (.search | map(.key) | length == (unique | length))'
check "the file it starts" test -f "Module/$(sed -n 's/.*"entry": *"\([^"]*\)".*/\1/p' Module/module.json)"
for part in 'function openEntry(key)' 'function back()' 'import OpenWave.Fonts 1.0' 'import OceanSettings 1.0'; do
    check "MainModule.qml has $part" holds Module/MainModule.qml "$part"
done
check "no comments in MainModule.qml" lacks Module/MainModule.qml //
check "nothing is left to fill in in a module" complete Module
make SettingsModule Module --project-id=org.example.long --project-name="$(printf 'N%.0s' {1..64})" > said
check "the longest name fits" valid_json Module/module.json '(.name | length) <= 64 and (.description | length) <= 256 and all(.search[]; (.title | length) <= 64 and (.detail | length) <= 128)'
check "a module with an id of the system" wrong reserved --template=SettingsModule --project-id=com.openwave.settings.extra
check "a module id with a digit in front" wrong "not a Settings module id" --template=SettingsModule --project-id=org.example.9lives

# OpenWave's own team
for id in com.openwave.teamtool com.openwave.apps.teamtool; do
    team QtQuick Team --project-name="Team Tool" --project-id=$id --extra-libs=support > output
    check "$id" grep -qxF "id = \"$id\"" Team/Application.toml
    check "$id is a bundle of the system" holds Team/CMakeLists.txt "openwave_install_bundle(team-tool $id SYSTEM)"
    for file in CMakeLists.txt libs/support/CMakeLists.txt src/Main.qml; do
        check "the folder of $id in $file" holds Team/$file "/System/Applications/$id/"
        check "only that one in $file" not grep -qE "(^|[^m])/Applications/$id" Team/$file
    done
    check "where $id belongs" holds output "they belong in the OS image"
done
check "the manifest of a system bundle" "$root/scripts/openwave-tool" bundle-manifest Team/Application.toml manifest.json --system
check "which isn't one of an application" not "$root/scripts/openwave-tool" bundle-manifest Team/Application.toml manifest.json
team QtQuick Team --project-name="Team Tool" --project-id=org.openwave.teamtool > output
check "org.openwave.teamtool is an application" holds Team/CMakeLists.txt "openwave_install_bundle(team-tool org.openwave.teamtool)"
check "in the folder of applications" holds Team/CMakeLists.txt " /Applications/org.openwave.teamtool/share/icons"
check "without the note" lacks output "OS image"
team QtQuick Team --project-name="Team Tool" > said
check "the team's own default" grep -qxF 'id = "com.openwave.teamtool"' Team/Application.toml
team Applet Team --project-id=com.openwave.torch > said
check "an applet of the team" test -f Team/MainApplet.qml
team SettingsModule Team --project-id=com.openwave.settings.teamtool > said
check "a module of the team" grep -qE '"id": *"com.openwave.settings.teamtool"' Team/module.json
for template in QtQuick Applet SettingsModule; do
    check "$template with an id for Android" team_wrong "generated by appd" $template --project-id=org.openwave.android.calculator
    check "$template with an id for a web page" team_wrong "generated by appd" $template --project-id=org.openwave.webapp.example
    check "$template with the team's id in the usual tool" wrong reserved --template=$template --project-id=com.openwave.teamtool
done
check "a wrong version in the team's tool" team_wrong --project-version QtQuick --project-version=one
make QtQuick Plain --project-id=org.example.plain > output
check "no note in the usual tool" lacks output "OS image"
check "no system bundles either" lacks Plain/CMakeLists.txt SYSTEM

# In the SDK, the blueprints and packer.sh are in share/openwave, and somebody may have a link to the program
mkdir -p sdk/bin sdk/share/openwave links
cp "$tool" "$tool-ow" sdk/bin/
cp "$root/userspace/packer/packer.sh" sdk/share/openwave/
cp -r "$root/userspace/packer/sourcecreator/blueprints" sdk/share/openwave/
ln -s ../sdk/bin/sourcecreator-ow links/
check "in the SDK" sdk/bin/sourcecreator --template=QtQuick --directory=FromSdk
check "through a link" says MainApplet.qml links/sourcecreator-ow --template=Applet --directory=x --project-id=com.openwave.x --dry-run

finish
