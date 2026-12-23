#pragma once
// Куда выводить звук и с чего писать: список устройств Windows. Читается в стороне, меняется сам, когда устройство подключили.
#include <QList>
#include <QObject>
#include <functional>
#include <thread>

struct AudioDevice { QString id, name; };

class AudioDevices : public QObject {
    Q_OBJECT
public:
    enum Kind { Out, In };
    explicit AudioDevices(QObject *parent);
    ~AudioDevices() override;
    void refresh();
    bool ready() const { return m_ready; }
    const QList<AudioDevice> &list(Kind k) const { return m_list[k]; }
    std::function<QList<AudioDevice>(Kind)> read;  // автотест подменяет

signals:
    void changed();

private:
    QList<AudioDevice> m_list[2];
    bool m_ready = false, m_busy = false, m_again = false;
    std::thread m_thread;
    struct Watch;
    Watch *m_watch = nullptr;
};
