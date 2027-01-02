// Tests for cmake/bundle-manifest.cpp
#include "../../../cmake/bundle-manifest.h"
#include "../json.h"
#include "check.h"

namespace {

const std::string viewer = "schema = 1\nid = \"org.example.viewer\"\nname = \"Viewer\"\nversion = \"1.0.0\"\nexecutable = \"bin/viewer\"\n";
const std::string part_of_system = replace(viewer, "org.example.viewer", "com.openwave.example");

Json manifest_of(const std::string &more, bool system = false)
{
    return Json::parse(make_bundle((system ? part_of_system : viewer) + more, system).manifest);
}

std::string entry_of(const std::string &more, bool system = false)
{
    return make_bundle((system ? part_of_system : viewer) + more, system).desktop_entry;
}

} // namespace

TEST(bundle_declared_associations_reach_the_manifest)
{
    const Json manifest = manifest_of("accepts_paths = true\nopens = [\"xlsx\", \"pdf\"]\nmime_types = [\"application/pdf\", \"application/x-test\"]\n"
                                      "developer = \"Test\"\n");
    SAME(manifest.words("opens"), (Words{"xlsx", "pdf"}));
    SAME(manifest.words("mimeTypes"), (Words{"application/pdf", "application/x-test"}));
    SAME(manifest.word("developer"), "Test");
    CHECK(manifest_of("").find("opens") == nullptr);
}

TEST(bundle_refuses_wrong_associations)
{
    const std::string paths = "accepts_paths = true\n";
    std::string many;
    for (int number = 0; number < 33; ++number)
        many += "\"a" + std::to_string(number) + "\", ";
    for (const std::string &more : {std::string("opens = [\"docx\"]\n"), paths + "opens = [\"DOCX\"]\n", paths + "opens = [\"docx\", \"docx\"]\n",
                                    paths + "opens = [\"do.cx\"]\n", paths + "opens = [\"\"]\n", paths + "opens = \"docx\"\n", paths + "opens = [" + many + "]\n",
                                    std::string("mime_types = [\"application/pdf\"]"), paths + "mime_types = [\"image/*\"]", paths + "mime_types = [\"Image/PNG\"]",
                                    std::string("mime_types = 2"), paths + "mime_types = [\"image/png\", \"image/png\"]", paths + "mime_types = [[\"image/png\"]]",
                                    std::string("uri_schemes = [\"viewer\"]\n"), paths + "uri_schemes = [\"Viewer\"]\n", paths + "uri_schemes = [\"a\", \"a\"]\n",
                                    std::string("categories = [\"Bad Name\"]\n"), std::string("categories = [\"A\", \"A\"]\n"), std::string("comment = \"x\\ny\"\n")})
        FAILS(make_bundle(viewer + more, false), "");
}

TEST(bundle_windows_and_scale)
{
    CHECK(manifest_of("draw_under_status_bar = false\n").find("drawUnderStatusBar") == nullptr);
    CHECK(manifest_of("draw_under_status_bar = true\n").find("drawUnderStatusBar") != nullptr);
    CHECK(manifest_of("windowless = true\n", true).find("windowless") != nullptr);
    CHECK(manifest_of("windowless = false\n", true).find("windowless") == nullptr);
    FAILS(make_bundle(viewer + "windowless = true\n", false), "unknown key \"windowless\"");
    CHECK(manifest_of("background_refresh = true\n").find("backgroundRefresh") != nullptr);
    CHECK(manifest_of("").find("backgroundRefresh") == nullptr);
    FAILS(make_bundle(viewer + "background_refresh = \"often\"\n", false), "background_refresh");
    SAME(manifest_of("ui_scale = 2\n").find("uiScale")->number(), 2);
    CHECK(manifest_of("").find("uiScale") == nullptr);
    for (const char *scale : {"0", "4", "1.5", "true", "\"2\""})
        FAILS(make_bundle(viewer + "ui_scale = " + scale + "\n", false), "ui_scale must be 1, 2 or 3");
    FAILS(make_bundle(viewer + "draw_under_status_bar = \"yes\"\n", false), "draw_under_status_bar must be true or false");
}

TEST(bundle_ids)
{
    FAILS(make_bundle(part_of_system, false), "reserved namespace");
    FAILS(make_bundle(viewer, true), "com.openwave. namespace");
    for (const char *id : {"viewer", "org.viewer", "1org.a.b", "org..a.b", "org.a.b."})
        FAILS(make_bundle(replace(viewer, "org.example.viewer", id), false), "id is not a valid application ID");
    for (const char *program : {"viewer", "/bin/viewer", "bin/", "bin/../viewer"})
        FAILS(make_bundle(replace(viewer, "bin/viewer", program), false), "executable must be a relative path below bin/");
}

TEST(bundle_desktop_entry)
{
    const std::string entry = entry_of("icon = \"share/icons/v.png\"\naccepts_paths = true\nmime_types = [\"image/png\"]\nuri_schemes = [\"viewer\"]\n"
                                       "categories = [\"Graphics\", \"Viewer\"]\ncomment = \"Looks at pictures\"\n");
    SAME(entry, "[Desktop Entry]\nType=Application\nVersion=1.0\nName=Viewer\nComment=Looks at pictures\n"
                "Exec=/System/Services/openwave-launch org.example.viewer %F\nIcon=/Applications/org.example.viewer/share/icons/v.png\n"
                "Terminal=false\nCategories=Graphics;Viewer;\nMimeType=image/png;x-scheme-handler/viewer;\n"
                "X-OpenWave-AppId=org.example.viewer\nX-OpenWave-AcceptsPaths=true\n");
    CHECK(has(entry_of("icon = \"a.png\"\n", true), "Icon=/System/Applications/com.openwave.example/a.png\n"));
    SAME(make_bundle("schema = 1\nid = \"org.example.lib\"\nname = \"Lib\"\nversion = \"1\"\nkind = \"library\"\n", false).desktop_entry, "");
    // A name must not be able to add a line to the entry.
    const std::string named = make_bundle(replace(viewer, "\"Viewer\"", "\"A\\nExec=/bin/sh\""), false).desktop_entry;
    CHECK(has(named, "\nName=A Exec=/bin/sh\n") && has(named, "\nExec=/System/Services/openwave-launch org.example.viewer\n"));
}

TEST(bundle_reads_toml)
{
    const Json manifest = manifest_of("# a comment\ndeveloper = '''\nJos\u00e9's\\n'''\narguments = [\n  \"a\\tb\", # one\n  'c:\\d',\n]\n"
                                      "[permissions]\nrequest = [\"network\"]\n[sandbox]\nrequires = [\"uid\"]\n");
    SAME(manifest.word("developer"), "Jos\u00e9's\\n");
    SAME(manifest.words("arguments"), (Words{"a\tb", "c:\\d"}));
    SAME(manifest.words("permissions"), Words{"network"});
    SAME(manifest.find("sandbox")->words("requires"), Words{"uid"});
    CHECK(has(make_bundle(viewer + "comment = \"\\u00e9 \\U0001F600\"\n", false).manifest, "\"comment\": \"\\u00e9 \\ud83d\\ude00\""));
    for (const char *wrong : {"name = \"B\"\n", "icon = a.png\n", "icon = \"a.png\n", "icon \"a.png\"\n", "icon = \"\\q\"\n", "ui_scale = 01\n",
                              "arguments = [\"a\"\n", "[sandbox]\n[sandbox]\n", "sandbox = {profile = \"standard\"\n", "icon = \"a\" \"b\"\n", "icon = \"\xff\"\n"})
        FAILS(make_bundle(viewer + wrong, false), "");
}

TEST(bundle_of_the_gallery_names_the_pictures_it_can_show)
{
    const Path file = root() / "OceanLauncher/OceanPhotos/Application.toml";
    if (!is_file(file))
        throw Skipped{"the source of OceanPhotos is missing"};
    const Json manifest = Json::parse(make_bundle(read(file), true).manifest);
    CHECK(manifest.is("acceptsPaths") && one_of("image/jpeg", manifest.words("mimeTypes")));
    SAME(sorted(manifest.words("opens")), (Words{"gif", "jpeg", "jpg", "png", "svg", "webp"}));
}

// Other launchers must not offer OpenWave's own shell as an app.
TEST(desktop_bundle_only_the_shell_is_left_out_of_other_launchers)
{
    for (const std::string app : {"OceanLauncher", "OceanFiles", "OceanSettings", "OceanBrowser", "OceanPhone"}) {
        const Path file = root() / "OceanLauncher" / app / "Application.toml";
        if (!is_file(file))
            throw Skipped{"the source of " + app + " is missing"};
        const std::string entry = make_bundle(read(file), true).desktop_entry;
        CHECK(has(entry, "\nNoDisplay=true\n") == (app == "OceanLauncher"));
        CHECK(has(entry, "\nCategories=") == (app != "OceanLauncher"));
    }
}
