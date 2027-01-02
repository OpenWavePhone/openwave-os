#include "entries.h"

std::string mime_cache(const Path &applications)
{
    std::map<std::string, std::string> types;
    for (const Path &entry : files_like(applications, "*.desktop")) {
        std::string group;
        for (const std::string &line : lines(read(entry))) {
            if (starts(line, "["))
                group = line;
            else if (group == "[Desktop Entry]" && starts(line, "MimeType="))
                for (const std::string &type : split(cut(line, "=").second, ';'))
                    if (!type.empty())
                        types[type] += entry.filename().string() + ";";
        }
    }
    std::string text = "[MIME Cache]\n";
    for (const auto &[type, names] : types)
        text += type + "=" + names + "\n";
    return text;
}

bool former_entry(const std::string &path)
{
    static const Words paths = {"usr/share/applications/ocean-browser.desktop", "usr/share/applications/ocean-files.desktop",
                                "usr/share/applications/ocean-settings.desktop", "usr/share/pixmaps/ocean-browser.svg",
                                "usr/share/pixmaps/ocean-files.svg", "usr/share/pixmaps/ocean-settings.png"};
    return one_of(path, paths);
}
