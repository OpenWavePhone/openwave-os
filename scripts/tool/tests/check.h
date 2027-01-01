// The tests' own few words. A test ends at its first failed check.
#pragma once

#include "../base.h"

#include <sstream>

struct Skipped {
    std::string reason;
};

class Test {
public:
    Test(const char *name, void (*body)());
    static int run_all(const Words &parts);      // those with one of PARTS in their name, or all
};
#define TEST(name) \
    static void name(); \
    static const Test name##_test(#name, name); \
    static void name()

[[noreturn]] void failed(const char *file, int line, const std::string &what);

template<typename T>
std::string shown(const T &value)
{
    std::ostringstream text;
    if constexpr (std::is_same_v<T, Words>)
        text << "[" << join(value, ", ") << "]";
    else
        text << value;
    return text.str();
}

#define CHECK(condition) \
    do { \
        if (!(condition)) \
            failed(__FILE__, __LINE__, #condition); \
    } while (false)

#define SAME(found, wanted) \
    do { \
        const std::decay_t<decltype(found)> found_ = (found); \
        const std::decay_t<decltype(found)> wanted_ = (wanted); \
        if (!(found_ == wanted_)) \
            failed(__FILE__, __LINE__, #found " is " + shown(found_) + "\n    instead of " + shown(wanted_)); \
    } while (false)

// The expression fails, and says PART
#define FAILS(expression, part) \
    do { \
        std::string said_ = "nothing"; \
        try { \
            expression; \
        } catch (const std::exception &problem) { \
            said_ = std::string("error: ") + problem.what(); \
        } \
        if (!starts(said_, "error: ") || !has(said_, part)) \
            failed(__FILE__, __LINE__, #expression " says " + said_ + "\n    instead of an error with " + part); \
    } while (false)

// A command that was started has ended well, or has failed and its errors name PART
#define WORKS(started) \
    do { \
        const Said said_ = (started); \
        if (said_.code) \
            failed(__FILE__, __LINE__, #started " ends with " + std::to_string(said_.code) + ": " + said_.output + said_.errors); \
    } while (false)

#define REFUSES(started, part) \
    do { \
        const Said said_ = (started); \
        if (!said_.code || !has(said_.errors, part)) \
            failed(__FILE__, __LINE__, #started " ends with " + std::to_string(said_.code) + " and says " + said_.errors + "\n    instead of an error with " + part); \
    } while (false)

// A file with its folders
Path put(const Path &file, std::string_view text = {}, mode_t mode = 0644);
Path put_link(const Path &file, const std::string &to);
Words sorted(Words words);
// Skips the test unless these programs are installed
void needs(const Words &programs);
// A command of openwave-tool, the way the build starts it, with more environment variables
Said tool(const Words &words, const std::map<std::string, std::string> &with = {});
// When a file was written last, to see that it wasn't written again
long long written(const Path &file);
