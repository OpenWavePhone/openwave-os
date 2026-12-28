#include "CalculatorEngine.h"

#include <QScopeGuard>
#include <QTest>
#include <QVariantMap>
#include <locale.h>

class EngineTest : public QObject
{
    Q_OBJECT

    static void press(CalculatorEngine &engine, const QString &keys)
    {
        for (const QChar key : keys) {
            if (key.isDigit())
                engine.digit(key.digitValue());
            else if (key == u'.')
                engine.point();
            else if (key == u'%')
                engine.percent();
            else if (key == u'(')
                engine.openParenthesis();
            else if (key == u')')
                engine.closeParenthesis();
            else if (key == u'=')
                engine.equals();
            else if (key == u'~')
                engine.negate();
            else if (key == u'<')
                engine.backspace();
            else if (key == u'-')
                engine.operation(QStringLiteral("−"));
            else if (key == u'*')
                engine.operation(QStringLiteral("×"));
            else if (key == u'/')
                engine.operation(QStringLiteral("÷"));
            else
                engine.operation(QString(key));
        }
    }

private slots:
    void results_data()
    {
        QTest::addColumn<QString>("keys");
        QTest::addColumn<QString>("result");
        const auto row = [](const char *keys, const char *result) {
            QTest::newRow(keys) << QString::fromUtf8(keys) << QString::fromUtf8(result);
        };
        row("2+3*4=", "14");
        row("(2+3)*4=", "20");
        row("10-4-3=", "3");
        row("100/4/5=", "5");
        row("0.1+0.2=", "0.3");
        row("0.1+0.2-0.3=", "0");
        row("1/3*3=", "1");
        row("100.01-100=", "0.01");
        row("200+10%=", "220");
        row("200-10%=", "180");
        row("200*10%=", "20");
        row("50%=", "0.5");
        row("-5+2=", "−3");
        row("6*-7=", "−42");
        row("5~+8=", "3");
        row("9-4~=", "13");
        row("2(3+1)=", "8");
        row("-(2+3)=", "−5");
        row("6*-(2+3)=", "−30");
        row("12/-(1+2)=", "−4");
        row("-(-(2+3))=", "5");
        row("9+~(2+3)=", "4");
        row("-(2+3=", "−5");
        row("-(2+3)%=", "−0.05");
        row("200+~(5+5)%=", "180");
        row("-(<4=", "−4");
        row("(2+3=", "5");
        row("7+=", "7");
        row("7+*2=", "14");
        row("5.*2=", "10");
        row("1000000*1000=", "1,000,000,000");
        row("999999999999999*999999999999999=", "1E30");
        row("1/100000000000=", "1E−11");
        row("12<3+1=", "14");
        row("007+1=", "8");
        row("2=+3=", "5");
    }

    void results()
    {
        QFETCH(QString, keys);
        QFETCH(QString, result);
        CalculatorEngine engine;
        press(engine, keys);
        QCOMPARE(engine.error(), QString());
        QCOMPARE(engine.expression(), result);
    }

    void commaDecimalLocale()
    {
        locale_t locale = nullptr;
        for (const char *name : {"uk_UA.UTF-8", "de_DE.UTF-8", "fr_FR.UTF-8"}) {
            locale = newlocale(LC_NUMERIC_MASK, name, nullptr);
            if (locale)
                break;
        }
        if (!locale)
            QSKIP("No decimal-comma locale installed");
        const locale_t previous = uselocale(locale);
        const auto restore = qScopeGuard([&] {
            uselocale(previous);
            freelocale(locale);
        });
        QVERIFY(previous);

        CalculatorEngine engine;
        press(engine, QStringLiteral("0.1+0.2"));
        QCOMPARE(engine.secondary(), QStringLiteral("0.3"));
        engine.equals();
        QCOMPARE(engine.expression(), QStringLiteral("0.3"));
        QCOMPARE(engine.history().first().toMap().value(QStringLiteral("result")).toString(),
                 QStringLiteral("0.3"));
        press(engine, QStringLiteral("1234+1="));
        QCOMPARE(engine.expression(), QStringLiteral("1,235"));
        press(engine, QStringLiteral("15/100000000000="));
        QCOMPARE(engine.expression(), QStringLiteral("1.5E−10"));
    }

    void preview()
    {
        CalculatorEngine engine;
        press(engine, QStringLiteral("1234"));
        QCOMPARE(engine.expression(), QStringLiteral("1,234"));
        QCOMPARE(engine.secondary(), QString());
        press(engine, QStringLiteral("+1"));
        QCOMPARE(engine.secondary(), QStringLiteral("1,235"));
        press(engine, QStringLiteral("="));
        QCOMPARE(engine.secondary(), QStringLiteral("1,234+1="));
    }

    void digitAfterResultStartsOver()
    {
        CalculatorEngine engine;
        press(engine, QStringLiteral("2+2=7"));
        QCOMPARE(engine.expression(), QStringLiteral("7"));
    }

    void divisionByZeroKeepsTheExpression()
    {
        CalculatorEngine engine;
        press(engine, QStringLiteral("8/0="));
        QVERIFY(!engine.error().isEmpty());
        QCOMPARE(engine.expression(), QStringLiteral("8÷0"));
        press(engine, QStringLiteral("<2="));
        QCOMPARE(engine.error(), QString());
        QCOMPARE(engine.expression(), QStringLiteral("4"));
    }

    void negativeGroupPreviewAndHistory()
    {
        CalculatorEngine engine;
        engine.negate();
        engine.parenthesis();
        press(engine, QStringLiteral("2+3"));
        engine.parenthesis();
        QCOMPARE(engine.expression(), QStringLiteral("−(2+3)"));
        QCOMPARE(engine.secondary(), QStringLiteral("−5"));
        engine.equals();
        QCOMPARE(engine.history().size(), 1);
        const auto entry = engine.history().first().toMap();
        QCOMPARE(entry.value(QStringLiteral("expression")).toString(), QStringLiteral("−(2+3)"));
        QCOMPARE(entry.value(QStringLiteral("result")).toString(), QStringLiteral("−5"));
    }

    void negativeGroupDivisionByZero()
    {
        CalculatorEngine engine;
        press(engine, QStringLiteral("-(8/0)="));
        QVERIFY(!engine.error().isEmpty());
        QVERIFY(engine.history().isEmpty());
    }

    void smartParenthesis()
    {
        CalculatorEngine engine;
        engine.parenthesis();
        press(engine, QStringLiteral("2+3"));
        engine.parenthesis();
        QCOMPARE(engine.expression(), QStringLiteral("(2+3)"));
        engine.parenthesis();
        QCOMPARE(engine.expression(), QStringLiteral("(2+3)×("));
    }

    void negativeAfterAddition()
    {
        CalculatorEngine engine;
        press(engine, QStringLiteral("9+~4"));
        QCOMPARE(engine.expression(), QStringLiteral("9+(−4)"));
        press(engine, QStringLiteral("="));
        QCOMPARE(engine.expression(), QStringLiteral("5"));
    }

    void history()
    {
        CalculatorEngine engine;
        press(engine, QStringLiteral("2*21="));
        press(engine, QStringLiteral("1+1="));
        QCOMPARE(engine.history().size(), 2);
        QCOMPARE(engine.history().first().toMap().value(QStringLiteral("result")).toString(), QStringLiteral("2"));
        engine.clear();
        press(engine, QStringLiteral("8+"));
        engine.recall(1);
        press(engine, QStringLiteral("="));
        QCOMPARE(engine.expression(), QStringLiteral("50"));
        engine.clearHistory();
        QCOMPARE(engine.history().size(), 0);
    }

    void limits()
    {
        CalculatorEngine engine;
        press(engine, QString(40, u'9'));
        QCOMPARE(engine.expression(), QStringLiteral("999,999,999,999,999"));
        engine.clear();
        for (int index = 0; index < 500; ++index)
            press(engine, QStringLiteral("(1+"));
        press(engine, QStringLiteral("1="));
        QVERIFY(!engine.expression().isEmpty());
        engine.recall(-1);
        engine.recall(99);
        engine.operation(QStringLiteral("x"));
        engine.digit(12);
    }
};

QTEST_GUILESS_MAIN(EngineTest)
#include "tst_engine.moc"
