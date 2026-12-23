#include "notify.h"
#include <QApplication>
#include <QIcon>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QWidget>

Notifier::Notifier(QWidget *window) : QObject(window) {
    m_hide.setSingleShot(true);
    m_hide.setInterval(60000);
    connect(&m_hide, &QTimer::timeout, this, [this] { if (m_icon) m_icon->hide(); });
}

bool Notifier::iconVisible() const { return m_icon && m_icon->isVisible(); }

void Notifier::show(const QString &title, const QString &text, bool error) {
    if (instead) return instead(title, text);
    if (!m_icon) {
        QIcon icon = QApplication::windowIcon();
        if (icon.isNull()) icon = static_cast<QWidget *>(parent())->style()->standardIcon(QStyle::SP_ComputerIcon);
        m_icon = new QSystemTrayIcon(icon, this);
        const auto click = [this] { m_icon->hide(); if (onClick) onClick(); };
        connect(m_icon, &QSystemTrayIcon::messageClicked, this, click);
        connect(m_icon, &QSystemTrayIcon::activated, this, click);
    }
    m_icon->setToolTip(title);
    m_icon->show();
    if (error) m_icon->showMessage(title, text, QSystemTrayIcon::Warning);
    else m_icon->showMessage(title, text, m_icon->icon());
    m_hide.start();
}
