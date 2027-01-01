// As much of a terminal as the display needs: it shows what the user would see
#pragma once

#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

class Screen {
public:
    Screen(int columns, int rows) : columns(columns), rows(rows), bottom(rows - 1), grid(size_t(rows), std::string(size_t(columns), ' ')) {}

    void feed(std::string_view text)
    {
        for (const char character : text) {
            if (!sequence.empty()) {
                sequence += character;
                if (character >= 0x40 && character != '[') {
                    obey();
                    sequence.clear();
                }
            } else if (character == '\x1b') {
                sequence = character;
            } else if (character == '\n') {
                next_line();
                column = 0;
            } else if (character == '\r') {
                column = 0;
            } else {
                put(character);
            }
        }
    }

    std::string line(int number) const
    {
        const std::string &all = grid[size_t(number)];
        return all.substr(0, all.find_last_not_of(' ') + 1);
    }
    std::string text(int from = 0, int to = -1) const
    {
        std::string all;
        for (int number = from; number < (to < 0 ? rows : to); ++number)
            all += line(number) + '\n';
        return all;
    }

    const int columns, rows;
    int top = 0, bottom;                                                       // the lines that scroll
    int scrolled = 0;
    bool cursor = true;

private:
    void scroll()
    {
        grid.erase(grid.begin() + top);
        grid.insert(grid.begin() + bottom, std::string(size_t(columns), ' '));
        ++scrolled;
    }
    void next_line()
    {
        if (row == bottom)
            scroll();
        else if (row < rows - 1)
            ++row;
    }
    void put(char character)
    {
        if (column >= columns) {
            column = 0;
            next_line();
        }
        grid[size_t(row)][size_t(column++)] = character;
    }
    void obey()
    {
        int first = 0, second = 0;
        const int given = std::sscanf(sequence.c_str(), "\x1b[%d;%d", &first, &second);
        switch (sequence.back()) {
        case 'H':
            row = std::clamp(first - 1, 0, rows - 1);
            column = std::clamp(second - 1, 0, columns - 1);
            break;
        case 'K':
            std::fill(grid[size_t(row)].begin() + std::min(column, columns), grid[size_t(row)].end(), ' ');
            break;
        case 'r':
            top = given == 2 ? first - 1 : 0;
            bottom = given == 2 ? std::min(rows, second) - 1 : rows - 1;
            row = column = 0;
            break;
        case 'S':
            for (int i = 0; i < std::max(first, 1); ++i)
                scroll();
            break;
        case 'h':
        case 'l':
            cursor = sequence.back() == 'h';
            break;
        }
    }

    std::vector<std::string> grid;
    std::string sequence;
    int row = 0, column = 0;
};
