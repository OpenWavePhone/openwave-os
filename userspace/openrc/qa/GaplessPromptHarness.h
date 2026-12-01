#pragma once
#include <QDebug>
#include <QFile>
#include <QSet>
#include <QTimer>
#include <OpenWave/PromptRendererBackend.h>
#include <memory>

inline void installGaplessPromptHarness(QObject *owner, PromptRendererBackend *prompts)
{
    QFile cmdline(QStringLiteral("/proc/cmdline"));
    if (!cmdline.open(QIODevice::ReadOnly)) return;
    if (!cmdline.readAll().trimmed().split(' ').contains("openwave.qa=gapless")) return;
    struct State { QSet<QString> seen, answered; QString lastProgress; };
    auto state = std::make_shared<State>();
    auto *timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, [=] {
        const auto request = prompts->request();
        const QString id = request.value("id").toString();
        if (id.isEmpty() || prompts->busy()) return;
        const QString type = request.value("type").toString();
        const QString title = request.value("title").toString();
        if (type == "progress") {
            const QString line = QString("%1|%2|%3").arg(title, QString::number(request.value("progress").toDouble(), 'f', 2), request.value("status").toString());
            if (state->lastProgress != line) {
                state->lastProgress = line;
                qInfo().noquote() << "GAPLESS_QA progress" << line;
            }
            return;
        }
        if (type == "confirmation" && title.contains("install Gapless") && !state->seen.contains(id)) {
            state->seen.insert(id);
            qInfo().noquote() << "GAPLESS_QA install prompt visible title=" << title;
            QTimer::singleShot(2000, owner, [=] {
                if (prompts->request().value("id").toString() != id) return;
                prompts->respond(id, "accepted", "");
                qInfo().noquote() << "GAPLESS_QA install prompt accepted";
            });
            return;
        }
        if (request.value("applicationId").toString() != "com.github.neithern.g4music") return;
        if (!state->seen.contains(id)) {
            state->seen.insert(id);
            qInfo().noquote() << "GAPLESS_QA prompt visible title=" << request.value("title").toString()
                              << "choices=" << request.value("choices").toMap().keys().join(',');
            QTimer::singleShot(6000, owner, [=] {
                if (state->answered.contains(id) || prompts->request().value("id").toString() != id) return;
                state->answered.insert(id);
                prompts->respond(id, "accepted", "allow_permanent");
                qInfo().noquote() << "GAPLESS_QA prompt answered allow_permanent";
            });
        }
    });
    timer->start(250);
}
