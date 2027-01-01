#include "inputlisteneritem.h"
#include "layerpanelwindow.h"

#include <QFile>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

struct Request {
    int height;
    int zone;
    bool operator==(const Request &other) const { return height == other.height && zone == other.zone; }
};

static char *toString(const QList<Request> &requests)
{
    QByteArray text;
    for (const Request &request : requests)
        text += '(' + QByteArray::number(request.height) + ", " + QByteArray::number(request.zone) + ") ";
    return qstrdup(text.constData());
}

class KeyboardSize : public QObject
{
    Q_OBJECT

    // What the shell writes when the screen turns or the colour changes
    static void writeScreen(const QByteArray &size)
    {
        QFile file(qEnvironmentVariable("XDG_RUNTIME_DIR") + QStringLiteral("/openwave-keyboard-accent"));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("0.5800 0.7000 " + size + " 1\n");
    }

    std::unique_ptr<QQmlApplicationEngine> m_engine;
    LayerPanelWindow *m_window = nullptr;
    InputListenerItem *m_field = nullptr;
    QList<Request> m_requests;

private Q_SLOTS:
    void init()
    {
        writeScreen("768.0 1366.0");
        m_engine = std::make_unique<QQmlApplicationEngine>();
        m_engine->addImportPath(QStringLiteral(KEYBOARD_STYLES));
        m_engine->load(QUrl::fromLocalFile(QStringLiteral(KEYBOARD_QML)));
        QCOMPARE(m_engine->rootObjects().size(), 1);
        m_window = qobject_cast<LayerPanelWindow *>(m_engine->rootObjects().constFirst());
        QVERIFY(m_window);
        m_field = m_window->findChild<InputListenerItem *>();
        QVERIFY(m_field);
        m_window->resize(768, 682);
        m_field->setProperty("shown", true);
        QTRY_COMPARE(m_window->exclusiveZone(), 524);
        QCOMPARE(m_window->requestedHeight(), 682);
        m_requests.clear();
        connect(m_window, &LayerPanelWindow::requestChanged, this,
                [this] { m_requests.append({m_window->requestedHeight(), m_window->exclusiveZone()}); });
    }

    void cleanup()
    {
        m_engine.reset();
    }

    void turnsWithTheScreen()
    {
        writeScreen("1366.0 768.0");
        m_window->resize(1366, 682);
        QTRY_VERIFY(!m_requests.isEmpty());
        QCOMPARE(m_requests, (QList<Request>{{500, 384}}));

        m_requests.clear();
        writeScreen("768.0 1366.0");
        m_window->resize(768, 500);
        QTRY_VERIFY(!m_requests.isEmpty());
        QCOMPARE(m_requests, (QList<Request>{{682, 524}}));
    }

    void opensAfterTheScreenTurned()
    {
        m_field->setProperty("shown", false);
        QTRY_VERIFY(!m_window->isVisible());
        writeScreen("1366.0 768.0");
        m_field->setProperty("shown", true);
        m_requests.clear();
        m_window->resize(1366, 682);
        QTRY_VERIFY(!m_requests.isEmpty());
        QCOMPARE(m_requests.constLast(), (Request{500, 384}));
        for (const Request &request : std::as_const(m_requests))
            QVERIFY2(request.zone <= 384, "asked for more than half of the screen");
    }

    void keepsTheSizeWithoutTheFile()
    {
        QVERIFY(QFile::remove(qEnvironmentVariable("XDG_RUNTIME_DIR") + QStringLiteral("/openwave-keyboard-accent")));
        m_window->resize(768, 700);
        QCoreApplication::processEvents();
        QVERIFY(m_requests.isEmpty());
        QCOMPARE(m_window->exclusiveZone(), 524);
    }
};

int main(int argc, char **argv)
{
    QTemporaryDir runtime;
    qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
    qputenv("QT_IM_MODULE", "qtvirtualkeyboard");
    QGuiApplication application(argc, argv);
    KeyboardSize test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_size.moc"
