#pragma once
// «Настройки»: листы WinSetProject и WinSetHelp. Работают «Модели и ускорение», «Место на диске», «Размер и частота кадров» и «Помощь», остальные разделы серые.
#include "dialog.h"
#include "diskpages.h"
#include "helppage.h"
#include "workspace.h"

class SettingsWindow : public Dialog {
public:
    enum Section { Frame, Help, Models, Disk };
    SettingsWindow(QWidget *owner, Workspace &w, Library &library, Tasks &tasks, const QString &adapter);
    void refresh();
    ComboBox *sizeBox() const { return m_size; }
    ComboBox *fpsBox() const { return m_fps; }
    NumberField *widthField() const { return m_w; }
    NumberField *heightField() const { return m_h; }
    HelpPage *help() const { return m_help; }
    void show(Section s);
    using QWidget::show;
    ModelsPage *models() const { return m_models; }
    DiskPage *disk() const { return m_disk; }
    Control *modelsRow() const { return m_modelsRow; }
    Control *diskRow() const { return m_diskRow; }
    Control *helpRow() const { return m_helpRow; }
    Control *frameRow() const { return m_frameRow; }
    static int evenSide(double v);            // 16…8192, нечётное уменьшается на 1

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    void setFrame(int w, int h);
    void arrange();
    Workspace &m_workspace;
    Label *m_file, *m_note;
    ComboBox *m_size, *m_fps;
    NumberField *m_w, *m_h;
    HelpPage *m_help;
    ModelsPage *m_models = nullptr;           // создаются при первом открытии раздела
    DiskPage *m_disk = nullptr;
    Control *m_helpRow = nullptr, *m_frameRow = nullptr, *m_modelsRow = nullptr, *m_diskRow = nullptr;
    bool m_custom = false;
};
