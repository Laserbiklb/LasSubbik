#pragma once
// «Что нового» (лист WinNews), «О программе» (WinAbout), «Лицензии», список несохранённого перед обновлением
// и окно после двух падений подряд.
#include "dialog.h"
#include "startscreen.h"
#include "update.h"

class QScrollArea;

// Окно с прокручиваемой страницей до 400 точек и синей кнопкой внизу
class PageWindow : public Dialog {
public:
    Button *okButton() const { return m_ok; }
    void open(int top, bool dark, bool modal);  // top — отступ на листе высотой 768

protected:
    PageWindow(QWidget *owner, const QString &title, const QString &ok);
    void setPage(QWidget *page, int height);    // ширина страницы — kPage
    void keyPressEvent(QKeyEvent *e) override;
    static constexpr int kWide = 560, kPage = kWide - 40 - 14;
    Button *m_left = nullptr, *m_ok;

private:
    QScrollArea *m_scroll;
};

class NewsWindow : public PageWindow {
public:
    // previous — с какой версии обновились: всё после неё отмечено «новое»
    NewsWindow(QWidget *owner, const std::vector<core::VersionNote> &notes, const core::Version &now, const core::Version &previous);
    QStringList chips() const { return m_chips; }  // «2.0.1 у вас сейчас»
    QStringList lines() const { return m_lines; }

private:
    QStringList m_chips, m_lines;
};
QString versionDay(const std::string &date);       // «20 января», прошлый год — с годом

struct LicenseEntry { QString name, license, site, file, section; };
QList<LicenseEntry> licenses();                    // res/licenses/list.txt

class LicensesWindow : public PageWindow {
public:
    explicit LicensesWindow(QWidget *owner);
    Button *textsButton() const { return m_left; }
    std::function<void()> onTexts;
    std::function<void(const QString &file)> onText;           // щелчок по строке — полный текст
    const QList<Control *> &rows() const { return m_rows; }

private:
    QList<Control *> m_rows;
};

class AboutWindow : public Dialog {
public:
    explicit AboutWindow(QWidget *owner, const QString &version);
    void open();
    std::function<void()> onNews, onLicenses, onTelegram;
    Button *newsButton() const { return m_news; }
    Button *licensesButton() const { return m_licenses; }
    Button *telegramButton() const { return m_telegram; }
    Button *okButton() const { return m_ok; }

protected:
    void keyPressEvent(QKeyEvent *e) override;

private:
    Button *m_news, *m_licenses, *m_telegram, *m_ok;
};

// «Перед обновлением решите, что делать с несохранённой работой»
class PendingWindow : public Dialog {
public:
    PendingWindow(QWidget *owner, const QList<PendingWork> &work);
    void open();
    void setWork(const QList<PendingWork> &work);
    std::function<void(int)> onRestore, onDiscard;
    QList<Button *> restoreButtons() const { return m_restore; }
    QList<Button *> discardButtons() const { return m_discard; }

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    void arrange();
    Label *m_text;
    QList<PendingWork> m_work;
    QList<Label *> m_names, m_times;
    QList<Button *> m_restore, m_discard;
};

// Отдельный запуск «--trouble»: программа два раза подряд не пережила запуск
int runTroubleWindow(class QApplication &app, const QStringList &args);
