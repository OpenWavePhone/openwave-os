#pragma once
#include <QFile>
#include <QJSValue>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QTimer>
#include <QDebug>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QQuickWindow>
#include <memory>

inline QString browserDownloadQaUrl()
{
    QFile cmdline(QStringLiteral("/proc/cmdline"));
    if (!cmdline.open(QIODevice::ReadOnly)) return {};
    const auto words = cmdline.readAll().trimmed().split(' ');
    if (!words.contains("openwave.qa=browser-download")) return {};
    for (const auto &word : words)
        if (word.startsWith("openwave.browser-fixture=http://10.0.2.2:"))
            return QString::fromUtf8(word.mid(sizeof("openwave.browser-fixture=") - 1));
    return {};
}

inline void installBrowserDownloadHarness(QObject *owner, QQmlApplicationEngine *engine, OceanDownloadManager *downloads,
    BrowserPreferences *preferences)
{
    const QString url = browserDownloadQaUrl();
    if (url.isEmpty()) return;
    const QString base = url.left(url.lastIndexOf('/'));
    struct State {
        QElapsedTimer clock;
        bool started = false, failed = false;
        int step = 0, tabsBefore = 0;
        QString lastState, lastNotice;
        QStringList pillStates, notices;
    };
    auto state = std::make_shared<State>();
    auto *timer = new QTimer(owner);
    timer->setInterval(100);
    auto row = [downloads](const QString &name) {
        for (int i = 0; i < downloads->rowCount(); ++i) {
            const auto index = downloads->index(i);
            if (downloads->data(index, OceanDownloadManager::FileName).toString() == name) return i;
        }
        return -1;
    };
    auto tabCount = [](QObject *root) {
        const QVariant value = root->property("tabs");
        if (value.canConvert<QJSValue>()) return value.value<QJSValue>().property(QStringLiteral("length")).toInt();
        return int(value.toList().size());
    };
    auto describe = [downloads](int i) {
        const auto index = downloads->index(i);
        return QStringLiteral("name=%1 status=%2 mime=%3 bytes=%4/%5 exists=%6 error=%7")
            .arg(downloads->data(index, OceanDownloadManager::FileName).toString(),
                 downloads->data(index, OceanDownloadManager::Status).toString(),
                 downloads->data(index, OceanDownloadManager::MimeType).toString())
            .arg(downloads->data(index, OceanDownloadManager::ReceivedBytes).toLongLong())
            .arg(downloads->data(index, OceanDownloadManager::TotalBytes).toLongLong())
            .arg(downloads->data(index, OceanDownloadManager::FileExists).toBool())
            .arg(downloads->data(index, OceanDownloadManager::ErrorDetail).toString());
    };
    QObject::connect(timer, &QTimer::timeout, owner, [=] {
        if (engine->rootObjects().isEmpty()) return;
        auto *root = engine->rootObjects().first();
        auto *view = root->property("webView").value<QObject *>();
        if (!state->started) {
            if (!view || !view->property("ready").toBool() || !downloads->ready()) return;
            state->started = true;
            state->clock.start();
            qInfo() << "BROWSER_DL_QA READY";
        }
        const qint64 now = state->clock.elapsed();
        const QString pill = root->property("downloadPillState").toString();
        const bool shown = root->property("downloadPillShown").toBool();
        const QString current = QStringLiteral("%1/%2/%3/%4").arg(pill).arg(shown).arg(downloads->activeCount()).arg(downloads->activeName());
        if (current != state->lastState) {
            state->lastState = current;
            if (state->pillStates.isEmpty() || state->pillStates.last() != pill) state->pillStates.append(pill);
            qInfo().noquote() << "BROWSER_DL_QA STATE t=" << now << "pill=" << pill << "shown=" << shown
                << "count=" << downloads->activeCount() << "progress=" << downloads->activeProgress() << "name=" << downloads->activeName();
        }
        const QString notice = root->property("downloadNotice").toString();
        if (notice != state->lastNotice) {
            state->lastNotice = notice;
            if (!notice.isEmpty()) state->notices.append(notice);
            qInfo().noquote() << "BROWSER_DL_QA NOTICE t=" << now << notice;
        }
        const auto click = [view](const char *id) {
            QMetaObject::invokeMethod(view, "runJavaScript",
                Q_ARG(QString, QStringLiteral("document.getElementById('%1').click()").arg(QString::fromLatin1(id))),
                Q_ARG(QJSValue, QJSValue()));
        };
        const auto fail = [state](const QString &why) {
            state->failed = true;
            qCritical().noquote() << "BROWSER_DL_QA_FAIL" << why;
        };
        static const qint64 schedule[] = {3000, 10000, 30000, 33000, 40000, 47000, 51000, 56000, 58000, 64000, 70000};
        if (state->step >= int(sizeof(schedule) / sizeof(schedule[0])) || now < schedule[state->step]) return;
        const int step = state->step++;
        qInfo() << "BROWSER_DL_QA STEP" << step << "t=" << now;
        switch (step) {
        case 0:
            QMetaObject::invokeMethod(root, "navigate", Q_ARG(QVariant, QVariant(base + QStringLiteral("/dl"))));
            break;
        case 1:
            qInfo() << "BROWSER_DL_QA askOnDownload=" << preferences->askOnDownload();
            if (view->property("title").toString() != QStringLiteral("Download QA")) fail(QStringLiteral("fixture page did not load"));
            click("apk");
            break;
        case 2: {
            const int apk = row(QStringLiteral("F-Droid.apk"));
            if (apk < 0) fail(QStringLiteral("clicking the APK link did not start a download"));
            else {
                qInfo().noquote() << "BROWSER_DL_QA ROW" << describe(apk);
                const auto index = downloads->index(apk);
                if (downloads->data(index, OceanDownloadManager::Status).toString() != QStringLiteral("Completed")
                    || downloads->data(index, OceanDownloadManager::ReceivedBytes).toLongLong() != 8 * 1024 * 1024
                    || !downloads->data(index, OceanDownloadManager::FileExists).toBool())
                    fail(QStringLiteral("APK download incomplete"));
                else qInfo() << "BROWSER_DL_QA_PASS apk link downloaded";
            }
            if (!state->pillStates.contains(QStringLiteral("active")) || !state->pillStates.contains(QStringLiteral("done")))
                fail(QStringLiteral("pill did not show active and done: ") + state->pillStates.join(','));
            if (!state->notices.contains(QStringLiteral("Downloading F-Droid.apk")))
                fail(QStringLiteral("no start toast: ") + state->notices.join('|'));
            if (!pill.isEmpty()) fail(QStringLiteral("pill did not fade: ") + pill);
            click("rpm");
            break;
        }
        case 3: {
            const int rpm = row(QStringLiteral("openwave-test-1.0.rpm"));
            if (rpm < 0) fail(QStringLiteral("clicking the RPM link did not start a download"));
            else {
                qInfo().noquote() << "BROWSER_DL_QA ROW" << describe(rpm);
                if (downloads->data(downloads->index(rpm), OceanDownloadManager::Status).toString() != QStringLiteral("Completed"))
                    fail(QStringLiteral("RPM download incomplete"));
                else qInfo() << "BROWSER_DL_QA_PASS rpm link downloaded";
            }
            root->setProperty("downloadsPopupOpen", true);
            break;
        }
        case 4: {
            auto *popup = root->findChild<QQuickItem *>(QStringLiteral("browserDownloadsPopup"));
            if (!popup || !popup->isVisible()) fail(QStringLiteral("downloads popup not visible"));
            else qInfo() << "BROWSER_DL_QA_PASS popup visible";
            root->setProperty("downloadsPopupOpen", false);
            break;
        }
        case 5:
            if (!pill.isEmpty()) fail(QStringLiteral("pill still shown after popup closed: ") + pill);
            preferences->setAskOnDownload(false);
            click("apk");
            break;
        case 6:
            if (pill != QStringLiteral("active") || downloads->activeCount() != 1) fail(QStringLiteral("second APK not active: ") + pill);
            downloads->cancel(downloads->activeId());
            break;
        case 7: {
            const int second = row(QStringLiteral("F-Droid (1).apk"));
            if (second >= 0) qInfo().noquote() << "BROWSER_DL_QA ROW" << describe(second);
            if (downloads->rowCount() > 0) qInfo().noquote() << "BROWSER_DL_QA FIRST" << describe(0);
            if (downloads->data(downloads->index(0), OceanDownloadManager::Status).toString() != QStringLiteral("Cancelled"))
                fail(QStringLiteral("cancel did not cancel"));
            else qInfo() << "BROWSER_DL_QA_PASS cancel";
            if (!pill.isEmpty()) fail(QStringLiteral("pill still shown after cancel: ") + pill);
            break;
        }
        case 8: {
            state->tabsBefore = tabCount(root);
            auto *item = qobject_cast<QQuickItem *>(view);
            QQuickWindow *window = item ? item->window() : nullptr;
            if (!window) { fail(QStringLiteral("no window for pointer click")); break; }
            const QPointF scene = item->mapToScene(QPointF(item->width() / 2, 40));
            const QPointF global = window->mapToGlobal(scene.toPoint());
            QMouseEvent move(QEvent::MouseMove, scene, scene, global, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QMouseEvent press(QEvent::MouseButtonPress, scene, scene, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent release(QEvent::MouseButtonRelease, scene, scene, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(window, &move);
            QCoreApplication::sendEvent(window, &press);
            QCoreApplication::sendEvent(window, &release);
            qInfo() << "BROWSER_DL_QA pointer click on target=_blank link tabs=" << state->tabsBefore;
            break;
        }
        case 9: {
            const int tabs = tabCount(root);
            const QString address = view ? view->property("url").toString() : QString();
            qInfo().noquote() << "BROWSER_DL_QA after blank click tabs=" << tabs << "active=" << address
                << "title=" << (view ? view->property("title").toString() : QString());
            if (tabs != state->tabsBefore + 1 || !address.endsWith(QStringLiteral("/popup-target")))
                fail(QStringLiteral("target=_blank link did not open a new tab"));
            else qInfo() << "BROWSER_DL_QA_PASS target=_blank opened a new tab";
            state->tabsBefore = tabs;
            QMetaObject::invokeMethod(root, "navigate", Q_ARG(QVariant, QVariant(base + QStringLiteral("/autopopup"))));
            break;
        }
        case 10: {
            const int tabs = tabCount(root);
            const QString address = view ? view->property("url").toString() : QString();
            qInfo().noquote() << "BROWSER_DL_QA after auto popup tabs=" << tabs << "active=" << address;
            if (tabs != state->tabsBefore || !address.endsWith(QStringLiteral("/autopopup")))
                fail(QStringLiteral("script popup without a user gesture opened a tab"));
            else qInfo() << "BROWSER_DL_QA_PASS script popup blocked";
            const int rpm = row(QStringLiteral("openwave-test-1.0.rpm"));
            if (rpm < 0 || !downloads->data(downloads->index(rpm), OceanDownloadManager::FileExists).toBool())
                fail(QStringLiteral("completed RPM is reported missing"));
            else {
                qInfo() << "BROWSER_DL_QA open rpm";
                downloads->openFile(downloads->data(downloads->index(rpm), OceanDownloadManager::DownloadId).toString());
            }
            if (!state->failed) qInfo() << "BROWSER_DL_QA PASS downloads complete";
            timer->stop();
            QTimer::singleShot(12000, QCoreApplication::instance(), &QCoreApplication::quit);
            break;
        }
        }
    });
    timer->start();
}
