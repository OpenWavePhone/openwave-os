#include "CalculatorEngine.h"

#include <QVariantMap>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace {
constexpr int maximumDigits = 15;
constexpr size_t maximumTokens = 200;
constexpr size_t maximumHistory = 50;
const QChar plus(u'+');
const QChar minus(u'−');
const QChar times(u'×');
const QChar divide(u'÷');

long double combine(long double left, long double right)
{
    const long double result = left + right;
    const long double scale = std::max(std::fabs(left), std::fabs(right));
    return std::fabs(result) < scale * 1e-17L ? 0 : result;
}
}

CalculatorEngine::CalculatorEngine(QObject *parent)
    : QObject(parent)
{
}

QString CalculatorEngine::group(const QString &digits)
{
    QString result = digits;
    const int point = result.indexOf(u'.');
    for (int index = (point < 0 ? result.size() : point) - 3; index > 0; index -= 3)
        result.insert(index, u',');
    return result;
}

QString CalculatorEngine::format(long double value)
{
    if (value == 0)
        return QStringLiteral("0");
    const long double magnitude = std::fabs(value);
    std::ostringstream output;
    output.imbue(std::locale::classic());
    QString sign = value < 0 ? QString(minus) : QString();
    if (magnitude >= 1e15L || magnitude < 1e-9L) {
        output << std::scientific << std::setprecision(9) << magnitude;
        const QString raw = QString::fromStdString(output.str());
        const int split = raw.indexOf(u'e');
        QString mantissa = raw.left(split);
        while (mantissa.endsWith(u'0'))
            mantissa.chop(1);
        if (mantissa.endsWith(u'.'))
            mantissa.chop(1);
        const int exponent = raw.mid(split + 1).toInt();
        return sign + mantissa + u'E' + (exponent < 0 ? QString(minus) : QString()) + QString::number(std::abs(exponent));
    }
    const int decimals = std::max(0, 11 - static_cast<int>(std::floor(std::log10(magnitude))));
    output << std::fixed << std::setprecision(decimals) << magnitude;
    QString text = QString::fromStdString(output.str());
    if (text.contains(u'.')) {
        while (text.endsWith(u'0'))
            text.chop(1);
        if (text.endsWith(u'.'))
            text.chop(1);
    }
    return sign + group(text);
}

QString CalculatorEngine::render(const Tokens &tokens)
{
    QString result;
    QChar previous;
    for (const Token &token : tokens) {
        switch (token.kind) {
        case Kind::Number: {
            QString number = token.computed ? format(token.value) : group(token.text);
            if (token.negative) {
                number.prepend(minus);
                if (previous == plus || previous == minus)
                    number = u'(' + number + (token.text.isEmpty() && !token.computed ? QString() : QStringLiteral(")"));
            }
            result += number;
            break;
        }
        case Kind::Operator:
            result += token.symbol;
            break;
        case Kind::Open:
            if (token.negative)
                result += minus;
            result += u'(';
            break;
        case Kind::Close:
            result += u')';
            break;
        case Kind::Percent:
            result += u'%';
            break;
        }
        previous = token.kind == Kind::Operator ? token.symbol : QChar();
    }
    return result;
}

CalculatorEngine::Token CalculatorEngine::computedNumber(long double value)
{
    Token token{Kind::Number, QString(), QChar()};
    token.computed = true;
    token.negative = value < 0;
    token.value = std::fabs(value);
    return token;
}

CalculatorEngine::Tokens CalculatorEngine::trimmed(Tokens tokens)
{
    while (!tokens.empty()) {
        const Token &last = tokens.back();
        const bool unfinished = last.kind == Kind::Operator || last.kind == Kind::Open
            || (last.kind == Kind::Number && !last.computed && last.text.isEmpty());
        if (!unfinished)
            break;
        tokens.pop_back();
    }
    return tokens;
}

long double CalculatorEngine::factor(const Tokens &tokens, size_t &position, QString &error, bool &percentage)
{
    long double value = 0;
    percentage = false;
    if (position >= tokens.size())
        return value;
    const Token &token = tokens[position++];
    if (token.kind == Kind::Open) {
        value = sum(tokens, position, error);
        if (position < tokens.size() && tokens[position].kind == Kind::Close)
            ++position;
    } else if (token.kind == Kind::Number) {
        if (token.computed) {
            value = token.value;
        } else {
            // Input tokens always use a decimal point, regardless of LC_NUMERIC.
            std::istringstream input(token.text.toStdString());
            input.imbue(std::locale::classic());
            input >> value;
        }
    }
    if (token.negative)
        value = -value;
    while (position < tokens.size() && tokens[position].kind == Kind::Percent) {
        value /= 100;
        percentage = true;
        ++position;
    }
    return value;
}

long double CalculatorEngine::term(const Tokens &tokens, size_t &position, QString &error, bool &percentage)
{
    long double value = factor(tokens, position, error, percentage);
    while (position < tokens.size() && tokens[position].kind == Kind::Operator
           && (tokens[position].symbol == times || tokens[position].symbol == divide)) {
        const QChar symbol = tokens[position++].symbol;
        bool ignored = false;
        const long double right = factor(tokens, position, error, ignored);
        percentage = false;
        if (symbol == times) {
            value *= right;
        } else if (right == 0) {
            error = tr("Can’t divide by zero");
            value = 0;
        } else {
            value /= right;
        }
    }
    return value;
}

long double CalculatorEngine::sum(const Tokens &tokens, size_t &position, QString &error)
{
    bool percentage = false;
    long double value = term(tokens, position, error, percentage);
    while (position < tokens.size() && tokens[position].kind == Kind::Operator) {
        const QChar symbol = tokens[position++].symbol;
        long double right = term(tokens, position, error, percentage);
        if (percentage)
            right *= value;
        value = combine(value, symbol == minus ? -right : right);
    }
    return value;
}

bool CalculatorEngine::evaluate(const Tokens &tokens, long double &result, QString &error)
{
    size_t position = 0;
    error.clear();
    result = sum(tokens, position, error);
    if (error.isEmpty() && (!std::isfinite(result) || std::fabs(result) > 1e1000L))
        error = tr("Number is too large");
    return error.isEmpty();
}

QString CalculatorEngine::expression() const
{
    return render(m_tokens);
}

QString CalculatorEngine::secondary() const
{
    if (!m_finished.isEmpty())
        return m_finished + u'=';
    const Tokens tokens = trimmed(m_tokens);
    const bool computes = std::any_of(tokens.begin(), tokens.end(), [](const Token &token) {
        return token.kind == Kind::Operator || token.kind == Kind::Percent;
    });
    long double value = 0;
    QString ignored;
    return computes && evaluate(tokens, value, ignored) ? format(value) : QString();
}

QString CalculatorEngine::error() const
{
    return m_error;
}

bool CalculatorEngine::empty() const
{
    return m_tokens.empty();
}

QVariantList CalculatorEngine::history() const
{
    QVariantList list;
    for (const Entry &entry : m_history)
        list.append(QVariantMap{{QStringLiteral("expression"), entry.expression},
                                {QStringLiteral("result"), format(entry.value)}});
    return list;
}

bool CalculatorEngine::endsWithValue() const
{
    if (m_tokens.empty())
        return false;
    const Token &last = m_tokens.back();
    return last.kind == Kind::Close || last.kind == Kind::Percent
        || (last.kind == Kind::Number && (last.computed || !last.text.isEmpty()));
}

int CalculatorEngine::openCount() const
{
    int count = 0;
    for (const Token &token : m_tokens)
        count += token.kind == Kind::Open ? 1 : token.kind == Kind::Close ? -1 : 0;
    return count;
}

void CalculatorEngine::startOver()
{
    if (!m_finished.isEmpty())
        m_tokens.clear();
    resume();
}

void CalculatorEngine::resume()
{
    m_finished.clear();
    m_error.clear();
}

void CalculatorEngine::publish()
{
    emit changed();
}

void CalculatorEngine::digit(int value)
{
    if (value < 0 || value > 9)
        return;
    startOver();
    const QString character = QString::number(value);
    if (!m_tokens.empty() && m_tokens.back().kind == Kind::Number) {
        Token &number = m_tokens.back();
        if (number.computed) {
            number.computed = false;
            number.negative = false;
            number.text = character;
        } else if (number.text == QStringLiteral("0")) {
            number.text = character;
        } else if (QString(number.text).remove(u'.').size() < maximumDigits) {
            number.text += character;
        }
    } else if (m_tokens.size() < maximumTokens) {
        if (endsWithValue())
            m_tokens.push_back({Kind::Operator, QString(), times});
        m_tokens.push_back({Kind::Number, character, QChar()});
    }
    publish();
}

void CalculatorEngine::point()
{
    startOver();
    if (!m_tokens.empty() && m_tokens.back().kind == Kind::Number) {
        Token &number = m_tokens.back();
        if (number.computed) {
            number.computed = false;
            number.negative = false;
            number.text = QStringLiteral("0.");
        } else if (!number.text.contains(u'.')) {
            number.text = number.text.isEmpty() ? QStringLiteral("0.") : number.text + u'.';
        }
    } else if (m_tokens.size() < maximumTokens) {
        if (endsWithValue())
            m_tokens.push_back({Kind::Operator, QString(), times});
        m_tokens.push_back({Kind::Number, QStringLiteral("0."), QChar()});
    }
    publish();
}

void CalculatorEngine::operation(const QString &symbol)
{
    if (symbol.size() != 1 || (symbol[0] != plus && symbol[0] != minus && symbol[0] != times && symbol[0] != divide))
        return;
    const QChar next = symbol[0];
    resume();
    if (m_tokens.size() >= maximumTokens)
        return;
    if (!m_tokens.empty() && m_tokens.back().kind == Kind::Number && !m_tokens.back().computed) {
        if (m_tokens.back().text.isEmpty()) {
            if (next == minus)
                return publish();
            m_tokens.pop_back();
        } else if (m_tokens.back().text.endsWith(u'.')) {
            m_tokens.back().text.chop(1);
        }
    }
    const bool signedNumber = next == minus
        && (m_tokens.empty() || m_tokens.back().kind == Kind::Open
            || (m_tokens.back().kind == Kind::Operator
                && (m_tokens.back().symbol == times || m_tokens.back().symbol == divide)));
    if (signedNumber) {
        Token number{Kind::Number, QString(), QChar()};
        number.negative = true;
        m_tokens.push_back(number);
    } else if (endsWithValue()) {
        m_tokens.push_back({Kind::Operator, QString(), next});
    } else if (!m_tokens.empty() && m_tokens.back().kind == Kind::Operator) {
        m_tokens.back().symbol = next;
    }
    publish();
}

void CalculatorEngine::percent()
{
    resume();
    if (endsWithValue() && m_tokens.size() < maximumTokens) {
        if (m_tokens.back().kind == Kind::Number && m_tokens.back().text.endsWith(u'.'))
            m_tokens.back().text.chop(1);
        m_tokens.push_back({Kind::Percent, QString(), QChar()});
    }
    publish();
}

void CalculatorEngine::parenthesis()
{
    if (openCount() > 0 && endsWithValue())
        closeParenthesis();
    else
        openParenthesis();
}

void CalculatorEngine::openParenthesis()
{
    resume();
    // A pending minus applies to the whole group, not an empty number.
    if (!m_tokens.empty() && m_tokens.back().kind == Kind::Number
        && m_tokens.back().negative && !m_tokens.back().computed && m_tokens.back().text.isEmpty()) {
        m_tokens.back().kind = Kind::Open;
    } else if (m_tokens.size() + 1 < maximumTokens) {
        if (endsWithValue())
            m_tokens.push_back({Kind::Operator, QString(), times});
        m_tokens.push_back({Kind::Open, QString(), QChar()});
    }
    publish();
}

void CalculatorEngine::closeParenthesis()
{
    resume();
    if (openCount() > 0 && endsWithValue() && m_tokens.size() < maximumTokens)
        m_tokens.push_back({Kind::Close, QString(), QChar()});
    publish();
}

void CalculatorEngine::negate()
{
    resume();
    if (!m_tokens.empty() && m_tokens.back().kind == Kind::Number) {
        Token &number = m_tokens.back();
        number.negative = !number.negative;
        if (!number.negative && !number.computed && number.text.isEmpty())
            m_tokens.pop_back();
    } else if ((m_tokens.empty() || m_tokens.back().kind == Kind::Operator || m_tokens.back().kind == Kind::Open)
               && m_tokens.size() < maximumTokens) {
        Token number{Kind::Number, QString(), QChar()};
        number.negative = true;
        m_tokens.push_back(number);
    }
    publish();
}

void CalculatorEngine::backspace()
{
    resume();
    if (m_tokens.empty())
        return publish();
    Token &last = m_tokens.back();
    if (last.kind == Kind::Open && last.negative) {
        last.kind = Kind::Number;
    } else if (last.kind == Kind::Number && !last.computed && !last.text.isEmpty()) {
        last.text.chop(1);
        if (last.text.isEmpty() && !last.negative)
            m_tokens.pop_back();
    } else {
        m_tokens.pop_back();
    }
    publish();
}

void CalculatorEngine::clear()
{
    m_tokens.clear();
    resume();
    publish();
}

void CalculatorEngine::equals()
{
    if (!m_finished.isEmpty())
        return;
    const Tokens tokens = trimmed(m_tokens);
    if (tokens.empty() || (tokens.size() == 1 && tokens.front().computed))
        return;
    long double value = 0;
    if (!evaluate(tokens, value, m_error))
        return publish();
    Tokens shown = tokens;
    int open = 0;
    for (const Token &token : tokens)
        open += token.kind == Kind::Open ? 1 : token.kind == Kind::Close ? -1 : 0;
    for (; open > 0; --open)
        shown.push_back({Kind::Close, QString(), QChar()});
    m_finished = render(shown);
    m_tokens = {computedNumber(value)};
    m_history.insert(m_history.begin(), {m_finished, value});
    if (m_history.size() > maximumHistory)
        m_history.pop_back();
    emit historyChanged();
    publish();
}

void CalculatorEngine::recall(int index)
{
    if (index < 0 || static_cast<size_t>(index) >= m_history.size())
        return;
    const long double value = m_history[static_cast<size_t>(index)].value;
    startOver();
    if (!m_tokens.empty() && m_tokens.back().kind == Kind::Number)
        m_tokens.pop_back();
    if (m_tokens.size() + 1 < maximumTokens) {
        if (endsWithValue())
            m_tokens.push_back({Kind::Operator, QString(), times});
        m_tokens.push_back(computedNumber(value));
    }
    publish();
}

void CalculatorEngine::clearHistory()
{
    if (m_history.empty())
        return;
    m_history.clear();
    emit historyChanged();
}
