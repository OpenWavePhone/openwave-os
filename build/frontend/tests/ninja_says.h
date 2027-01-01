// What Ninja writes into its pipe, made by hand
#pragma once

#include <cstdint>
#include <string>

namespace ninja_says {

inline std::string number(uint64_t value)
{
    std::string text;
    for (; value >= 0x80; value >>= 7)
        text += char((value & 0x7f) | 0x80);
    return text + char(value);
}

inline std::string field(int name, uint64_t value)
{
    return number(uint64_t(name) << 3) + number(value);
}

inline std::string field(int name, const std::string &text)
{
    return number(uint64_t(name) << 3 | 2) + number(text.size()) + text;
}

inline std::string with_length(const std::string &message)
{
    return number(message.size()) + message;
}

inline std::string total(long count)
{
    return field(1, field(1, uint64_t(count)));
}

inline std::string begun()
{
    return field(2, field(1, uint64_t(4)));
}

inline std::string ended()
{
    return field(3, std::string());
}

inline std::string started(long id, const std::string &description, const std::string &command = "true", bool console = false,
                           const std::string &output = "o")
{
    return field(4, field(1, uint64_t(id)) + field(2, uint64_t(5)) + field(4, output) + field(5, description) + field(6, command)
                     + (console ? field(7, uint64_t(1)) : ""));
}

inline std::string finished(long id, int status = 0, const std::string &output = {}, long at = 1005)
{
    const uint64_t with_sign = status < 0 ? uint64_t(-int64_t(status)) * 2 - 1 : uint64_t(status) * 2;
    return field(5, field(1, uint64_t(id)) + field(2, uint64_t(at)) + field(3, with_sign) + field(4, output));
}

inline std::string message(const std::string &text, int level = 0)
{
    return field(6, field(1, uint64_t(level)) + field(2, text));
}

} // namespace ninja_says
