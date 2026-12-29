#pragma once
// «Настройки»: слева разделы, справа карточки. Всё применяется сразу. Раздел строится, когда его открыли впервые.
#include "dialog.h"
#include "diskpages.h"
#include "helppage.h"
#include "keyspage.h"
#include "settingspages.h"
#include "workspace.h"

class SettingsWindow : public Dialog {
public:
    enum Section { Frame, Help, Models, Disk, General, Sound, Keys, Translate, Prompts, Words };
    static constexpr int kSections = 10;
    std::function<void(int w, int h)> onFrame;                 // новый размер кадра: пересчитывает главное окно
    SettingsWindow(QWidget *owner, Workspace &w, Library &library, Tasks &tasks, const QString &adapter, const SettingsLinks &links);
    void refresh();
    ComboBox *sizeBox() const { return m_size; }
    ComboBox *fpsBox() const { return m_fps; }
    NumberField *widthField() const { return m_w; }
    NumberField *heightField() const { return m_h; }
    HelpPage *help() const { return m_help; }
    void show(Section s);
    std::function<void(GeneralPage *)> onGeneral;  // «Общее» построено
    using QWidget::show;
    Section section() const { return m_section; }
    template <class T> T *page(Section s) const { return static_cast<T *>(m_page[s]); }
    ModelsPage *models() const { return page<ModelsPage>(Models); }
    DiskPage *disk() const { return page<DiskPage>(Disk); }
    GeneralPage *general() const { return page<GeneralPage>(General); }
    SoundPage *sound() const { return page<SoundPage>(Sound); }
    KeysPage *keys() const { return page<KeysPage>(Keys); }
    TranslatePage *translate() const { return page<TranslatePage>(Translate); }
    PromptsPage *prompts() const { return page<PromptsPage>(Prompts); }
    WordsPage *words() const { return page<WordsPage>(Words); }
    Control *row(Section s) const { return m_row[s]; }
    Control *modelsRow() const { return m_row[Models]; }
    Control *diskRow() const { return m_row[Disk]; }
    Control *helpRow() const { return m_row[Help]; }
    Control *frameRow() const { return m_row[Frame]; }
    static core::Project chosen(core::Project p, bool size);
    static int evenSide(double v);            // 16…8192, нечётное уменьшается на 1

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    void setFrame(int w, int h);                               // через onFrame
    void arrange();
    Workspace &m_workspace;
    Label *m_file, *m_note;
    ComboBox *m_size, *m_fps;
    NumberField *m_w, *m_h;
    HelpPage *m_help;
    QWidget *m_page[kSections]{};             // создаются при первом открытии раздела; у «Размера и частоты» своей страницы нет
    Control *m_row[kSections]{};
    Section m_section = Frame;
    bool m_custom = false;
};
