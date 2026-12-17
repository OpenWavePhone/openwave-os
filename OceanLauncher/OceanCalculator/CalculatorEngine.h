#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <vector>

class CalculatorEngine : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString expression READ expression NOTIFY changed)
    Q_PROPERTY(QString secondary READ secondary NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool empty READ empty NOTIFY changed)
    Q_PROPERTY(QVariantList history READ history NOTIFY historyChanged)

public:
    explicit CalculatorEngine(QObject *parent = nullptr);

    QString expression() const;
    QString secondary() const;
    QString error() const;
    bool empty() const;
    QVariantList history() const;

    Q_INVOKABLE void digit(int value);
    Q_INVOKABLE void point();
    Q_INVOKABLE void operation(const QString &symbol);
    Q_INVOKABLE void percent();
    Q_INVOKABLE void parenthesis();
    Q_INVOKABLE void openParenthesis();
    Q_INVOKABLE void closeParenthesis();
    Q_INVOKABLE void negate();
    Q_INVOKABLE void backspace();
    Q_INVOKABLE void clear();
    Q_INVOKABLE void equals();
    Q_INVOKABLE void recall(int index);
    Q_INVOKABLE void clearHistory();

signals:
    void changed();
    void historyChanged();

private:
    enum class Kind { Number, Operator, Open, Close, Percent };

    struct Token {
        Kind kind;
        QString text;
        QChar symbol;
        long double value = 0;
        bool computed = false;
        bool negative = false;
    };

    struct Entry {
        QString expression;
        long double value;
    };

    using Tokens = std::vector<Token>;

    static QString format(long double value);
    static QString group(const QString &digits);
    static QString render(const Tokens &tokens);
    static Tokens trimmed(Tokens tokens);
    static bool evaluate(const Tokens &tokens, long double &result, QString &error);
    static long double sum(const Tokens &tokens, size_t &position, QString &error);
    static long double term(const Tokens &tokens, size_t &position, QString &error, bool &percentage);
    static long double factor(const Tokens &tokens, size_t &position, QString &error, bool &percentage);
    static Token computedNumber(long double value);

    bool endsWithValue() const;
    int openCount() const;
    void startOver();
    void resume();
    void publish();

    Tokens m_tokens;
    std::vector<Entry> m_history;
    QString m_error;
    QString m_finished;
};
