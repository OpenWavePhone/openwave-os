#pragma once

#include <QObject>
#include <QThreadPool>

class PlaybackVolume final : public QObject
{
    Q_OBJECT

public:
    explicit PlaybackVolume(QObject *parent = nullptr);
    ~PlaybackVolume() override;

    Q_INVOKABLE void adjust(int delta);

signals:
    void adjusted();

private:
    QThreadPool m_pool;
};
