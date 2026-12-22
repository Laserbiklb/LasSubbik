#pragma once
// Окна неполадок: «Отчёт о неполадке» (лист WinReport), после падения и зависания — оно же,
// «Не отвечает» и «Сведения о компьютере».
#include "dialog.h"
#include "report.h"
#include <QPlainTextEdit>

// Поле на несколько строк
class TextArea : public QPlainTextEdit {
public:
    TextArea(const QString &name, int limit, QWidget *parent);
    QString text() const { return toPlainText(); }

private:
    int m_limit;
};

class ReportWindow : public Dialog {
    Q_OBJECT
public:
    enum Kind { Help, Crash, Hang };
    // prepare зовётся в фоне: складывает папку случая; после падения она уже готова
    ReportWindow(QWidget *owner, Kind kind, const QString &folder, ReportSender &sender, std::function<void()> prepare = {});
    void open();                              // место — с листа
    std::function<void()> onRestart;
    // Из «Справки» окно закрывается сразу, а итог говорит плашка программы
    std::function<void(ReportSender::Result, const QString &why, std::function<void()> saveAs)> onResult;
    std::function<QString(const QString &name)> pickSave;
    std::function<void(const QString &file)> openFile;
    void setRestart(bool on);                 // программу уже запустили — кнопки больше нет
    void save();

    TextArea *textField() const { return m_text; }
    TextField *contactField() const { return m_contact; }
    Switch *projectSwitch() const { return m_project; }
    Button *filesButton() const { return m_files; }
    Button *sendButton() const { return m_send; }
    Button *saveButton() const { return m_save; }
    Button *secondButton() const { return m_second; }  // «Отмена», «Перезапустить»
    QList<QWidget *> rows() const { return m_rows; }
    QString status() const { return m_status->text(); }
    const ReportFit &fitted() const { return m_fit; }
    bool ready() const { return m_ready; }

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    void refresh();
    void arrange();
    void send();
    ReportText texts() const;
    void finish(const QString &status, bool canSave);
    const Kind m_kind;
    const std::shared_ptr<report::CaseFolder> m_folder;
    ReportSender &m_sender;
    QString m_version;
    QList<ReportPart> m_parts;
    ReportFit m_fit;
    bool m_ready = false, m_opened = false, m_done = false, m_restart = true;
    Label *m_lead, *m_what, *m_how, *m_with, *m_note, *m_status, *m_optional, *m_without;
    TextArea *m_text;
    TextField *m_contact;
    Switch *m_project;
    Button *m_files, *m_save, *m_second, *m_send;
    QList<QWidget *> m_rows;
    int m_top = 0;                            // от какой строки начинается форма
};

class ComputerWindow : public Dialog {
    Q_OBJECT
public:
    ComputerWindow(QWidget *owner, const QString &display, const QString &data);
    void open();
    QString text() const { return m_text->text(); }
    Button *copyButton() const { return m_copy; }

private:
    Label *m_text;
    Button *m_copy, *m_close;
};

// Отдельный запуск программы, который открывает сторож: --crash папка или --hang папка --block имя
int runCrashWindow(class QApplication &app, const QStringList &args);
