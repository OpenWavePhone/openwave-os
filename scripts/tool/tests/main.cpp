// The tests of openwave-tool. scripts/openwave-tool check builds and starts them.
#include "check.h"

#include <algorithm>
#include <cstdio>

namespace {

struct Entry {
    std::string name;
    void (*body)();
};

std::vector<Entry> &tests()
{
    static std::vector<Entry> list;
    return list;
}

} // namespace

Test::Test(const char *name, void (*body)())
{
    tests().push_back({replace(name, "_", " "), body});
}

int Test::run_all(const Words &parts)
{
    size_t good = 0, bad = 0, skipped = 0;
    std::sort(tests().begin(), tests().end(), [](const Entry &one, const Entry &other) { return one.name < other.name; });
    for (const Entry &test : tests()) {
        if (!parts.empty() && std::none_of(parts.begin(), parts.end(), [&](const std::string &part) { return has(test.name, part); }))
            continue;
        std::string problem;
        try {
            test.body();
            ++good;
            continue;
        } catch (const Skipped &skip) {
            std::printf("skipped  %s: %s\n", test.name.c_str(), skip.reason.c_str());
            ++skipped;
            continue;
        } catch (const std::exception &error) {
            problem = error.what();
        }
        std::printf("FAILED   %s\n  %s\n", test.name.c_str(), problem.c_str());
        ++bad;
    }
    std::printf("%zu passed, %zu failed, %zu skipped\n", good, bad, skipped);
    return bad || !(good + skipped) ? 1 : 0;
}

void failed(const char *file, int line, const std::string &what)
{
    fail(Path(file).filename().string() + ":" + std::to_string(line) + ": " + what);
}

Path put(const Path &file, std::string_view text, mode_t mode)
{
    make_folders(file.parent_path());
    write(file, text);
    set_mode(file, mode);
    return file;
}

Path put_link(const Path &file, const std::string &to)
{
    make_folders(file.parent_path());
    make_link(to, file);
    return file;
}

Words sorted(Words words)
{
    std::sort(words.begin(), words.end());
    return words;
}

void needs(const Words &programs)
{
    for (const std::string &name : programs)
        if (!find_program(name))
            throw Skipped{"needs " + name};
}

Said tool(const Words &words, const std::map<std::string, std::string> &with)
{
    Words all = {root() / "scripts/openwave-tool"};
    all.insert(all.end(), words.begin(), words.end());
    return ask({.words = all, .with = with});
}

long long written(const Path &file)
{
    const timespec when = information(file).st_mtim;
    return when.tv_sec * 1000000000LL + when.tv_nsec;
}

int main(int count, char **given)
{
    limit_memory(1024);
    return Test::run_all(Words(given + 1, given + count));
}
