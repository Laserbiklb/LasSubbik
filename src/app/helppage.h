#pragma once
// «Настройки → Помощь»: лист WinSetHelp.
#include "controls.h"

class HelpPage : public QWidget {
public:
    explicit HelpPage(QWidget *parent);
    std::function<void()> onReport, onComputer, onFolder, onNews, onCheck, onGuide, onGuideAgain, onGpu;
    std::function<void(bool)> onAuto, onGuideFirst;
    void setGuideFirst(bool on) { m_first->setChecked(on); }
    Button *gpuButton() const { return m_gpu; }
    Button *guideButton() const { return m_guide; }
    Button *againButton() const { return m_again; }
    Switch *firstSwitch() const { return m_first; }
    void setChecking(bool on) { m_check->setEnabled(!on); }
    void setAuto(bool on) { m_auto->setChecked(on); }
    Button *newsButton() const { return m_news; }
    Button *checkButton() const { return m_check; }
    Switch *autoSwitch() const { return m_auto; }
    Button *reportButton() const { return m_report; }
    Button *computerButton() const { return m_computer; }
    Button *folderButton() const { return m_folder; }

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    struct Row { QString text, sub; QList<QWidget *> right; int top = 0, height = 44; bool first = false; };
    struct Card { QString title; int top = 0; QList<Row> rows; };
    QList<Card> m_cards;
    int m_end = 0;
    Button *m_report, *m_computer, *m_folder, *m_news, *m_check, *m_guide, *m_again, *m_gpu;
    Switch *m_auto, *m_first;
};
