#include "DropletInput.h"

#include <QGuiApplication>
#include <QInputMethod>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>
#include <QtPlugin>
#include <memory>

Q_IMPORT_PLUGIN(DropletInputContextPlugin)

class SurfaceItem : public QQuickItem
{
public:
    QRectF cursor{4, 500, 1, 40};

    explicit SurfaceItem(QQuickItem *parent) : QQuickItem(parent)
    {
        setFlag(ItemAcceptsInputMethod);
    }

    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override
    {
        if (query == Qt::ImEnabled)
            return true;
        if (query == Qt::ImCursorRectangle)
            return cursor;
        return QQuickItem::inputMethodQuery(query);
    }

    void report(const QRectF &rect)
    {
        cursor = rect;
        updateInputMethod(Qt::ImQueryInput);
    }
};

class DropletInputTest : public QObject
{
    Q_OBJECT

    QQmlEngine m_engine;
    std::unique_ptr<QObject> m_root;
    QQuickWindow *m_window = nullptr;

    QQuickItem *item(const char *name) const
    {
        return m_window->findChild<QQuickItem *>(QString::fromLatin1(name));
    }

private slots:
    void init()
    {
        QQmlComponent component(&m_engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Window
            Window {
                width: 400; height: 600; visible: true
                TextInput { objectName: "text"; y: 500; width: 300; height: 40 }
                TextInput { objectName: "digits"; y: 100; width: 300; height: 40; inputMethodHints: Qt.ImhDigitsOnly }
                Item { objectName: "plain"; width: 10; height: 10 }
            })", QUrl());
        m_root.reset(component.create());
        QVERIFY2(m_root, qPrintable(component.errorString()));
        m_window = qobject_cast<QQuickWindow *>(m_root.get());
        m_window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(m_window));
        DropletInput::instance()->dismiss();
    }

    void cleanup()
    {
        DropletInput::instance()->dismiss();
        m_root.reset();
        m_window = nullptr;
    }

    void environmentIsLeftAsItWas()
    {
        QCOMPARE(qgetenv("QT_IM_MODULE"), QByteArray("inherited"));
        QCOMPARE(qgetenv("QT_IM_MODULES"), QByteArray("wayland;ibus"));
    }

    void focusingATextFieldOpens()
    {
        item("text")->forceActiveFocus();
        QTRY_VERIFY(DropletInput::instance()->isOpen());
    }

    void focusingAnythingElseDoesNot()
    {
        item("plain")->forceActiveFocus();
        QTest::qWait(300);
        QVERIFY(!DropletInput::instance()->isOpen());
    }

    void showOpensForATextField()
    {
        item("text")->forceActiveFocus();
        QGuiApplication::inputMethod()->show();
        QTRY_VERIFY(DropletInput::instance()->isOpen());
        QVERIFY(QGuiApplication::inputMethod()->isVisible());
        QCOMPARE(DropletInput::instance()->field(), item("text"));
        QVERIFY(DropletInput::instance()->cursor().height() > 0);
        QVERIFY(!DropletInput::instance()->isNumeric());
    }

    void keyboardRectIsReported()
    {
        DropletInput::instance()->setKeyboardRect(QRectF(0, 76, 400, 524));
        item("text")->forceActiveFocus();
        QGuiApplication::inputMethod()->show();
        QTRY_COMPARE(QGuiApplication::inputMethod()->keyboardRectangle(), QRectF(0, 76, 400, 524));
        DropletInput::instance()->dismiss();
        QCOMPARE(QGuiApplication::inputMethod()->keyboardRectangle(), QRectF());
    }

    void typingReachesTheField()
    {
        QQuickItem *field = item("text");
        field->forceActiveFocus();
        QGuiApplication::inputMethod()->show();
        QTRY_VERIFY(DropletInput::instance()->isOpen());
        QSignalSpy accepted(field, SIGNAL(accepted()));
        DropletInput::instance()->commit(QStringLiteral("a"));
        DropletInput::instance()->commit(QStringLiteral("ş"));
        DropletInput::instance()->commit(QStringLiteral("b"));
        DropletInput::instance()->press(Qt::Key_Backspace);
        QCOMPARE(field->property("text").toString(), QStringLiteral("aş"));
        DropletInput::instance()->press(Qt::Key_Return);
        QCOMPARE(accepted.count(), 1);
    }

    void digitsFieldIsNumeric()
    {
        item("digits")->forceActiveFocus();
        QGuiApplication::inputMethod()->show();
        QTRY_VERIFY(DropletInput::instance()->isOpen());
        QVERIFY(DropletInput::instance()->isNumeric());
    }

    void movingBetweenFieldsStaysOpen()
    {
        item("text")->forceActiveFocus();
        QGuiApplication::inputMethod()->show();
        QTRY_VERIFY(DropletInput::instance()->isOpen());
        QSignalSpy changes(DropletInput::instance(), &DropletInput::openChanged);
        item("digits")->forceActiveFocus();
        QTest::qWait(300);
        QVERIFY(DropletInput::instance()->isOpen());
        QCOMPARE(changes.count(), 0);
    }

    void leavingTheFieldCloses()
    {
        item("text")->forceActiveFocus();
        QGuiApplication::inputMethod()->show();
        QTRY_VERIFY(DropletInput::instance()->isOpen());
        item("plain")->forceActiveFocus();
        QTRY_VERIFY(!DropletInput::instance()->isOpen());
        item("text")->forceActiveFocus();
        QTRY_VERIFY(DropletInput::instance()->isOpen());
    }

    void appLeavingItsFieldCloses()
    {
        auto *surface = new SurfaceItem(m_window->contentItem());
        surface->forceActiveFocus();
        QGuiApplication::inputMethod()->show();
        QTRY_VERIFY(DropletInput::instance()->isOpen());
        surface->report(QRectF());
        QTRY_VERIFY(!DropletInput::instance()->isOpen());
        QGuiApplication::inputMethod()->show();
        surface->report(QRectF(4, 200, 1, 40));
        QTRY_VERIFY(DropletInput::instance()->isOpen());
        QCOMPARE(DropletInput::instance()->cursor(), QRectF(4, 200, 1, 40));
    }

    void appWithoutACursorYetStaysOpen()
    {
        auto *surface = new SurfaceItem(m_window->contentItem());
        surface->cursor = QRectF();
        surface->forceActiveFocus();
        QGuiApplication::inputMethod()->show();
        QTRY_VERIFY(DropletInput::instance()->isOpen());
        surface->report(QRectF());
        QTest::qWait(300);
        QVERIFY(DropletInput::instance()->isOpen());
    }

    void hideFollowedByShowDoesNotBlink()
    {
        item("text")->forceActiveFocus();
        QGuiApplication::inputMethod()->show();
        QTRY_VERIFY(DropletInput::instance()->isOpen());
        QSignalSpy changes(DropletInput::instance(), &DropletInput::openChanged);
        QGuiApplication::inputMethod()->hide();
        QGuiApplication::inputMethod()->show();
        QTest::qWait(300);
        QVERIFY(DropletInput::instance()->isOpen());
        QCOMPARE(changes.count(), 0);
        QGuiApplication::inputMethod()->hide();
        QTRY_VERIFY(!DropletInput::instance()->isOpen());
    }

    void dismissThenShowAgain()
    {
        item("text")->forceActiveFocus();
        QGuiApplication::inputMethod()->show();
        QTRY_VERIFY(DropletInput::instance()->isOpen());
        DropletInput::instance()->dismiss();
        QVERIFY(!QGuiApplication::inputMethod()->isVisible());
        QGuiApplication::inputMethod()->show();
        QTRY_VERIFY(DropletInput::instance()->isOpen());
    }
};

int main(int argc, char **argv)
{
    qputenv("QT_IM_MODULE", "inherited");
    qputenv("QT_IM_MODULES", "wayland;ibus");
    DropletInput::selectInputMethod();
    QGuiApplication app(argc, argv);
    DropletInput::restoreEnvironment();
    DropletInputTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_dropletinput.moc"
