#pragma once
#include <QDebug>
#include <QFile>
#include <QSet>
#include <QTimer>
#include <OpenWave/PromptRendererBackend.h>
#include <memory>

inline void installGalleryPromptHarness(QObject *owner, PromptRendererBackend *prompts)
{
    QFile cmdline(QStringLiteral("/proc/cmdline"));
    if (!cmdline.open(QIODevice::ReadOnly) || !cmdline.readAll().trimmed().split(' ').contains("openwave.qa=gallery")) return;
    auto seen = std::make_shared<QSet<QString>>();
    auto *timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, [=] {
        const auto request = prompts->request();
        const QString id = request.value("id").toString();
        if (id.isEmpty() || prompts->busy() || seen->contains(id)) return;
        seen->insert(id);
        const QString title = request.value("title").toString();
        const QString type = request.value("type").toString();
        qInfo().noquote() << "GALLERY_QA prompt type=" << type << "title=" << title << "message=" << request.value("message").toString()
                          << "app=" << request.value("applicationId").toString();
        QTimer::singleShot(2000, owner, [=] {
            if (prompts->request().value("id").toString() != id) return;
            if (type == "selection") prompts->respond(id, "accepted", "allow_permanent");
            else prompts->respond(id, "accepted", "");
            qInfo().noquote() << "GALLERY_QA prompt answered" << type;
        });
    });
    timer->start(200);
}
