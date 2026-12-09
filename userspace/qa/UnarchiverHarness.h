#pragma once
#include <QDebug>
#include <QFile>
#include <QQmlApplicationEngine>
#include <QSet>
#include <QTimer>
#include <OpenWave/PromptRendererBackend.h>
#include <memory>
#include "../../../OceanLauncher/OceanLauncher/PortalFileChooserBackend.h"

inline void installUnarchiverHarness(QObject *owner, QQmlApplicationEngine *engine, PromptRendererBackend *prompts,
    PortalFileChooserBackend *portal)
{
    QFile cmdline(QStringLiteral("/proc/cmdline"));
    if (!cmdline.open(QIODevice::ReadOnly) || !cmdline.readAll().trimmed().split(' ').contains("openwave.qa=unarchiver")) return;
    struct State { QSet<QString> seen, answered, chosen; QString lastProgress; int passwords = 0; };
    auto state = std::make_shared<State>();
    auto *timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, [=] {
        if (!portal->requestId().isEmpty() && !portal->busy() && !state->chosen.contains(portal->requestId())
            && !engine->rootObjects().isEmpty()) {
            auto *picker = engine->rootObjects().first()->findChild<QObject *>(QStringLiteral("portalFileChooser"));
            if (picker && picker->property("phase").toString() == QStringLiteral("open")
                && picker->property("displayedRequestId").toString() == portal->requestId()) {
                state->chosen.insert(portal->requestId());
                const QString path = QStringLiteral("/Data/Users/ocean/Downloads/UnarchiverQA/chosen.zip");
                qInfo().noquote() << "UNARCHIVER_QA chooser visible app=" << portal->applicationId()
                                  << "accepts=" << portal->acceptsPath(path);
                QTimer::singleShot(1500, owner, [=] {
                    portal->choose({path});
                    qInfo().noquote() << "UNARCHIVER_QA chooser picked" << path;
                });
            }
        }
        const auto request = prompts->request();
        const QString id = request.value("id").toString();
        if (id.isEmpty() || prompts->busy()) return;
        const QString type = request.value("type").toString();
        const QString title = request.value("title").toString();
        const QString message = request.value("message").toString().replace('\n', QStringLiteral(" | "));
        if (type == "progress") {
            const QString line = QString("%1|%2|%3|%4").arg(title, message, QString::number(request.value("progress").toDouble(), 'f', 2),
                request.value("status").toString());
            if (state->lastProgress != line) {
                state->lastProgress = line;
                qInfo().noquote() << "UNARCHIVER_QA progress" << line;
            }
            return;
        }
        if (state->seen.contains(id)) return;
        state->seen.insert(id);
        qInfo().noquote() << "UNARCHIVER_QA prompt type=" << type << "title=" << title << "message=" << message
                          << "secret=" << request.value("secret").toBool() << "app=" << request.value("applicationId").toString();
        QTimer::singleShot(1500, owner, [=] {
            if (state->answered.contains(id) || prompts->request().value("id").toString() != id) return;
            state->answered.insert(id);
            if (type == "text_input") {
                const QString answer = state->passwords++ == 0 ? QStringLiteral("not-the-password") : QStringLiteral("opensesame");
                prompts->respond(id, "accepted", answer);
                qInfo().noquote() << "UNARCHIVER_QA answered password attempt" << state->passwords;
            } else {
                prompts->respond(id, "accepted", "");
                qInfo().noquote() << "UNARCHIVER_QA answered" << type;
            }
        });
    });
    timer->start(200);
}
