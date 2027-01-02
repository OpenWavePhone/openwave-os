// The .desktop files of the phone's apps
#include "check.h"

#include "../entries.h"
#include "../rootfs.h"

TEST(every_app_for_a_file_type_is_listed)
{
    const TemporaryFolder folder;
    for (const auto &[name, types] : {std::pair<std::string, std::string>{"b", "image/png;text/plain;"}, {"a", "image/png"}})
        put(folder.path / (name + ".desktop"), "[Desktop Entry]\nName=" + name + "\nMimeType=" + types + "\n[Desktop Action x]\nMimeType=text/html;\n");
    SAME(mime_cache(folder.path), "[MIME Cache]\nimage/png=a.desktop;b.desktop;\ntext/plain=b.desktop;\n");
}

TEST(former_entries_are_left_out)
{
    CHECK(!runtime_path("usr/share/applications/ocean-files.desktop", {}));
    CHECK(runtime_path("usr/share/applications/com.openwave.files.desktop", {}));
}
