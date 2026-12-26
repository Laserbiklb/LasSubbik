#pragma once
// Окно «Ключ Groq» и «Ключ AssemblyAI» (лист WinKeyGroq): где взять ключ и куда его вставить.
#include "controls.h"
#include "dialog.h"

class KeyWindow : public Dialog {
public:
    // service — «groq» или «assemblyai»
    KeyWindow(QWidget *owner, const QString &service, const QString &now);
    void ask();
    TextField *field() const { return m_field; }
    Button *okButton() const { return m_ok; }
    Button *cancelButton() const { return m_cancel; }
    QList<Button *> links() const { return m_links; }
    void fail(const QString &why) { m_field->setError(why); }
    std::function<bool(const QString &key)> onKey;     // ложь — сохранить не вышло, окно остаётся
    std::function<void(const QString &url)> openUrl;

private:
    TextField *m_field;
    Button *m_ok, *m_cancel;
    QList<Button *> m_links;
};
