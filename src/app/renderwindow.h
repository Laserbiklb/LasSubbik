#pragma once
// Окно «Рендер»: листы WinRender и WinRenderMore. Само ничего не запускает: отдаёт готовый заказ.
#include "dialog.h"
#include "popup.h"
#include "project.h"
#include "render.h"
#include "settings.h"
#include <QStringList>
#include <array>

// Что окно знает о проекте и компьютере
struct RenderAsk {
    core::Project project;                         // весь ролик
    core::RenderCan can;
    bool known = true;                             // видеокарту уже проверили
    core::RenderLessons lessons;
    core::RenderSetup setup;                       // с чем открыть
    QString preset;                                // какой набор выбирали: одинаковых может быть два
    std::vector<core::RenderPreset> own;           // свои наборы
    QString name, folder;
    QStringList files;                             // файлы проекта: имя готового не должно совпасть
    bool more = false;                             // открыто «Ещё»
    bool sound = true;                             // в файле будет звуковая дорожка
    // Можно ли взять картинку из исходника без пересжатия: отвечает потом, сколько она займёт; пусто — нельзя
    using Copied = std::function<void(std::optional<double>)>;
    std::function<void(const core::RenderSetup &, const core::RenderSpan &, Copied)> original;
    std::function<double(const core::RenderSpan &)> erasing;       // сколько секунд прибавит «Стереть»
};
struct RenderOrder {
    core::RenderSetup setup;
    core::RenderSpan span;
    core::RenderFrame frame;
    core::RenderClock clock;
    QString preset, name, folder, file;            // name — без «_отрезок»; file — полный путь
    double bytes = 0;                              // прикидка размера
    bool part = false;                             // «Только отрезок»
    bool replace = false;                          // прежний файл разрешили заменить
    bool off = false;                              // выключить компьютер в конце
};

class RenderWindow : public Dialog {
public:
    RenderWindow(QWidget *owner, RenderAsk ask);
    void open();
    void setCan(const core::RenderCan &can);       // видеокарту проверили, пока окно открыто
    const core::RenderSetup &setup() const { return m_s; }
    RenderOrder order() const;
    // Причина, по которой начать нельзя: строкой под числами. field — вернуть туда курсор
    enum class Field { None, Name, Folder };
    void refuse(const QString &why, Field field);
    void setBusy(bool on);                         // проверяются папка и файлы

    std::function<void(const RenderOrder &)> onStart;
    std::function<QString(const QString &now)> pickFolder;
    std::function<void(const std::vector<core::RenderPreset> &)> onPresets;     // свои наборы изменились
    std::function<void(bool)> onMore;

    // Для проверок
    ComboBox *presetBox() const { return m_preset; }
    ComboBox *sizeBox() const { return m_size; }
    ComboBox *boxBox() const { return m_box; }
    ComboBox *codecBox() const { return m_codec; }
    ComboBox *fpsBox() const { return m_fps; }
    ComboBox *soundBox() const { return m_sound; }
    ComboBox *normBox() const { return m_norm; }
    Segmented *qualityBox() const { return m_quality; }
    Segmented *makerBox() const { return m_maker; }
    TextField *nameField() const { return m_name; }
    TextField *folderField() const { return m_folder; }
    CheckBox *partCheck() const { return m_part; }
    CheckBox *check(int i) const { return m_checks[std::size_t(i)]; }      // 0 субтитры, 1 10 бит, 2 быстрее, 3 прозрачный, 4 выключить
    Button *startButton() const { return m_start; }
    Button *moreButton() const { return m_more; }
    Button *setsButton() const { return m_sets; }
    QString size() const { return m_values[0]->text(); }
    QString time() const { return m_values[1]->text(); }
    QString length() const { return m_values[2]->text(); }
    QString note() const { return m_note->text(); }
    QString extra() const { return m_extra->text(); }
    QList<MenuItem> presetItems();
    QList<MenuItem> sizeItems();
    QList<MenuItem> codecItems();
    QList<MenuItem> setsItems();

protected:
    void paintEvent(QPaintEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    void change(const std::function<void(core::RenderSetup &)> &f);
    void fit(core::RenderSetup want);              // привести к возможному; желание «Видеокарта» помнится
    void askOriginal();
    void refresh();                                // всё, что видно, — по нынешним настройкам
    void arrange();
    int arrange(int tight);                    // 0 — обычно, 2 — теснее некуда; ответ — нужная высота
    void start();
    void usePreset(const QString &name, const core::RenderSetup &s);
    bool gpuCan(core::RenderSetup s) const;
    QString presetName() const;                    // пусто — «Свои настройки»
    int ownAt(const QString &name) const;          // −1 — нет такого
    QString typed() const;                         // имя, каким оно станет
    core::RenderSpan span() const;
    void drop(ComboBox *box, const std::function<QList<MenuItem>()> &items);
    QStringList differs() const;                   // что под «Ещё» не как обычно
    void savePreset(const QString &was);           // was не пусто — переименовать
    void storePreset(const QString &was, const QString &name);

    RenderAsk m_ask;
    core::RenderSetup m_s;                         // то, что будет записано
    bool m_cpu = false;                            // чего хочет человек; m_s.cpu — что возможно
    QString m_chosen;
    int m_w = 0, m_h = 0;
    std::optional<core::RenderSpan> m_range;
    std::optional<double> m_copy;                  // картинка — из исходника: байт
    std::optional<std::pair<core::RenderSetup, core::RenderSpan>> m_copyFor;       // о каких настройках спросили
    bool m_open = false, m_replaced = false, m_touched = false;
    QString m_why;                                 // почему не начали
    QList<Label *> m_names, m_rare;                // подписи строк: всегда и под «Ещё»
    ComboBox *m_preset, *m_size, *m_box, *m_codec, *m_fps, *m_sound, *m_norm;
    Segmented *m_quality, *m_maker;
    CheckBox *m_part;
    std::array<CheckBox *, 5> m_checks{};
    TextField *m_name, *m_folder;
    Button *m_sets, *m_browse, *m_more, *m_cancel, *m_start;
    std::array<Label *, 3> m_heads{}, m_values{};
    Label *m_note, *m_extra;
    QRect m_plate;
    bool m_busy = false;
    int m_line = 0;                                // черта над «Ещё»; 0 — закрыто
};

QString renderFps(std::int64_t num, std::int64_t den);     // «30», «23,976»
QString renderLength(double seconds);                      // «1:24», «1:02:05»
