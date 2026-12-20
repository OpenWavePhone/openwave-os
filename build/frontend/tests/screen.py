import re

SEQUENCE = re.compile(r'\x1b\[([0-9;?]*)([A-Za-z])')


class Screen:
    def __init__(self, columns, rows):
        self.columns = columns
        self.rows = rows
        self.grid = [[' '] * columns for _ in range(rows)]
        self.row = 0
        self.column = 0
        self.top = 0
        self.bottom = rows - 1
        self.scrolled = 0

    def scroll_up(self, count=1):
        for _ in range(count):
            del self.grid[self.top]
            self.grid.insert(self.bottom, [' '] * self.columns)
            self.scrolled += 1

    def line_feed(self):
        if self.row == self.bottom:
            self.scroll_up()
        elif self.row < self.rows - 1:
            self.row += 1

    def put(self, character):
        if self.column >= self.columns:
            self.column = 0
            self.line_feed()
        self.grid[self.row][self.column] = character
        self.column += 1

    def feed(self, text):
        position = 0
        for match in SEQUENCE.finditer(text):
            self.plain(text[position:match.start()])
            self.sequence(match.group(1), match.group(2))
            position = match.end()
        self.plain(text[position:])

    def plain(self, text):
        for character in text:
            if character == '\n':
                self.line_feed()
                self.column = 0
            elif character == '\r':
                self.column = 0
            else:
                self.put(character)

    def sequence(self, parameters, final):
        numbers = [int(part) for part in parameters.split(';') if part.isdigit()]
        if parameters.startswith('?'):
            return
        if final == 'H':
            row = (numbers[0] if numbers else 1) - 1
            column = (numbers[1] if len(numbers) > 1 else 1) - 1
            self.row = max(0, min(self.rows - 1, row))
            self.column = max(0, min(self.columns - 1, column))
        elif final == 'K':
            for column in range(self.column, self.columns):
                self.grid[self.row][column] = ' '
        elif final == 'r':
            if len(numbers) >= 2:
                self.top = max(0, numbers[0] - 1)
                self.bottom = min(self.rows - 1, numbers[1] - 1)
            else:
                self.top = 0
                self.bottom = self.rows - 1
            self.row = 0
            self.column = 0
        elif final == 'S':
            self.scroll_up(numbers[0] if numbers else 1)

    def lines(self):
        return [''.join(row).rstrip() for row in self.grid]

    def text(self):
        return '\n'.join(self.lines())


class ScreenStream:
    def __init__(self, screen):
        self.screen = screen
        self.raw = []

    def write(self, text):
        self.raw.append(text)
        self.screen.feed(text)

    def flush(self):
        pass
