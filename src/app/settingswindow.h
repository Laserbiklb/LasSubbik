#pragma once
// «Настройки»: лист WinSetProject. Пока работает только «Размер и частота кадров», остальные разделы серые.
#include "dialog.h"
#include "workspace.h"

class SettingsWindow : public Dialog {
public:
    SettingsWindow(QWidget *owner, Workspace &w);
    void refresh();
    ComboBox *sizeBox() const { return m_size; }
    ComboBox *fpsBox() const { return m_fps; }
    NumberField *widthField() const { return m_w; }
    NumberField *heightField() const { return m_h; }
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
    bool m_custom = false;
};
