#pragma once
#include "cardwindow.h"
#include "guide.h"
#include "secondview.h"
#include "reframe.h"
#include "presets.h"
#include "about.h"
#include "collect.h"
#include "burned.h"
#include "commands.h"
#include "engineview.h"
#include "frame.h"
#include "historywindow.h"
#include "layout.h"
#include "fileimport.h"
#include "fxwindow.h"
#include "library.h"
#include "lightcopies.h"
#include "loudfit.h"
#include "notify.h"
#include "onewindow.h"
#include "betterwindow.h"
#include "scenewindow.h"
#include "voicewindow.h"
#include "catalog.h"
#include "player.h"
#include "protab.h"
#include "procue.h"
#include "propicture.h"
#include "pictureform.h"
#include "reportwindow.h"
#include "settings.h"
#include "settingsfile.h"
#include "settingswindow.h"
#include "separate.h"
#include "soundtab.h"
#include "cuelist.h"
#include "spellwindow.h"
#include "subsin.h"
#include "personwindow.h"
#include "beforewindow.h"
#include "fills.h"
#include "paints.h"
#include "offwindow.h"
#include "renderwindow.h"
#include "taskbar.h"
#include "looktab.h"
#include "captiondrag.h"
#include "startscreen.h"
#include "tabs.h"
#include "timelinepanel.h"
#include "toasts.h"
#include "updates.h"
#include "voiceover.h"
#include "workspace.h"
#include <atomic>
#include <stop_token>
#include <QBasicTimer>
#include <QTimer>
#include <QElapsedTimer>
#include <array>
#include "still.h"
#include "fontlater.h"
#include "fontwindow.h"
#include "cueeditor.h"
#include "coverwindow.h"
#include "cleantab.h"
#include "decortab.h"
#include "penbar.h"

enum class Panel { Left, Right, Preview, Timeline };
enum class Forming { None, Corners, Mesh };         // тянут углы надписи или её сетку
inline constexpr int kPanels = 4;

// Отдельное окно панели. Крестик возвращает панель на место, а не прячет.
namespace render { struct TakeResult; struct TakeJob; }

#include "servicewire.h"
#include "whospeaks.h"
#include "autosubs.h"
namespace neuro { class Bench; struct Ears; }
#include "keywindow.h"
#include "translatewindow.h"
#include "tongue.h"
#include "eyes.h"
#include "follower.h"
#include "holder.h"
#include "frametext.h"
class PanelWindow : public FrameWindow {
    Q_OBJECT
public:
    PanelWindow(QWidget *owner, QSize minimum);
    void setContent(QWidget *w);
    void takeContent();
    void setTitle(const QString &t);
    static constexpr int kCaption = 34;

signals:
    void backRequested();

protected:
    bool event(QEvent *e) override;           // брошенные файлы — главному окну
    void closeEvent(QCloseEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void paintEvent(QPaintEvent *) override;
    QSize minimumPoints() const override { return m_minimum; }

private:
    QWidget *m_content = nullptr;
    Label *m_title;
    QSize m_minimum;
};

class MainWindow : public FrameWindow {
    Q_OBJECT
public:
    MainWindow(engine::Engine &engine, Settings &settings, const QString &data);
    ~MainWindow() override;
    void open();  // показать в прошлом месте

    Commands &commands() { return m_commands; }
    KeyFilter &keys() { return m_keys; }
    Messages &messages() { return *m_messages; }
    HintBar *hintBar() const { return m_hint; }
    Workspace &workspace() { return *m_workspace; }
    StartScreen *startScreen() const { return m_start; }
    bool editing() const { return m_editing; }  // открыт проект; иначе — стартовый экран
    HistoryWindow *history() const { return m_history; }
    PersonWindow *peopleWindow() const { return m_people; }
    void openPeople();
    MenuItem bindMenu();                         // «Привязать к маске ▸» для выделенных
    void editBind(const char *title, const std::function<void(core::Project &)> &f, const char *said);
    MenuItem whoItem();                       // «Кто говорит ▸» для выделенных реплик
    SettingsWindow *settingsWindow() const { return m_settingsWindow; }
    void toggleHistory();
    void openSettings(int section = -1);      // −1 — прошлый раздел
    void saveSettingsFile();
    void loadSettingsFile();
    TransferWindow *transferWindow() const { return m_transfer; }
    std::function<QString(const QString &)> pickSettingsSave;
    std::function<QString()> pickSettingsLoad;
    std::function<void(const QString &)> openUrl;
    Tasks &tasks() { return *m_tasks; }
    Library &library() { return *m_library; }
    FontShop &fonts() { return *m_fonts; }
    FontWindow *fontWindow() const { return m_fontWindow; }
    LightCopies &lights() { return *m_lights; }
    PluginCatalog &plugins() { return *m_plugins; }
    VoiceOver &voice() { return *m_voice; }
    SidePanel *leftPanel() const { return m_left; }
    TaskStrip *strip() const { return m_strip; }
    Notifier &notifier() { return *m_notifier; }
    // Итог задачи: плашка, а если окно не на виду — ещё и уведомление Windows
    void tell(core::MessageKind kind, const QString &title, const QString &text, const QList<MessageAction> &actions, bool sticky, bool download, qint64 ms);
    void openReport();                        // «Отчёт о неполадке»
    void openComputer();
    ReportWindow *reportWindow() const { return m_reportWindow; }
    ComputerWindow *computerWindow() const { return m_computerWindow; }
    ReportSender &reports() { return m_reports; }
    std::function<void(const QString &)> showFolder;  // папка журнала в проводнике
    // «Рендер», renderwork.cpp
    void openRender();
    RenderWindow *renderWindow() const { return m_renderWindow; }
    Question *renderQuestion() const { return m_renderQuestion; }
    Button *renderButton() const { return m_render; }
    OffWindow *offWindow() const { return m_offWindow; }
    BeforeWindow *beforeWindow() const { return m_before; }
    std::function<core::RenderCan()> renderCard;           // автотест: видеокарта одна и та же на любом компьютере
    // Нужно ли что-то скачать для этого рендера: предлагает и потом зовёт run. Ложь — всё есть
    std::function<bool(const RenderOrder &o, const Library::Wanted &w)> renderFetch;
    const Taskbar &taskbar() const { return m_taskbar; }
    std::function<bool()> powerOff = turnOffComputer;              // автотест подставляет своё: настоящий ПК не выключать
    int offSeconds = 60;
    std::function<QString(const QString &now)> pickFrame;       // автотест: вместо окна сохранения
    std::function<render::TakeResult(const render::TakeJob &, std::stop_token)> renderWith;    // автотест: вместо настоящего рендера
    std::function<QString(const QString &now)> pickRender;         // окно Windows; автотест подставляет своё
    std::function<void(const QString &)> openFile, showFile;       // «Открыть файл», «Папка» с выделенным файлом
    Button *undoButton() const { return m_undo; }
    Button *redoButton() const { return m_redo; }
    QString projectText() const { return m_project->text(); }
    QWidget *dot() const { return m_dot; }
    bool unsavedDot() const { return m_dot->isVisible(); }
    Tab tab() const { return m_tab; }
    void setTab(Tab t);
    void setEach(bool on);                      // «Ставить точку при каждой правке»
    void showHint();                          // строка внизу окна
    Button *tabButton(int i) const { return m_tabs[i]; }
    Button *menuButton(int i) const { return m_menuButtons[i]; }
    void checkCuts();
    void checkFiles();                         // не сменились ли файлы проекта на диске, пока были в другой программе
    std::map<core::Id, std::string> m_fileMarks;
    bool m_checkingFiles = false;                          // картинку без фона переписали снаружи — фон вернуть
    void resizeFrame(int w, int h);                            // размер кадра проекта: всё остаётся на местах
    Menu *openedMenu() const { return m_menu; }
    Menu *buildMenu(int i);  // 0 — «Файл» … 3 — «Справка»
    void openMenu(int i, bool select = false);
    void toggleMenu();  // F10

    QWidget *panel(Panel p) const { return m_panel[int(p)].widget; }
    PanelWindow *panelWindow(Panel p) const { return m_panel[int(p)].window; }
    EngineView *preview() const { return m_preview; }
    Player &player() { return *m_player; }
    // Читает в стороне, потом ставит на таймлайн одним шагом; at — бросили на дорожки
    void importFiles(const QStringList &files, std::optional<core::DropAt> at = {});
    bool importing() const { return m_importing > 0; }
    LoudFit &loudFit() { return *m_fit; }
    SoundTab &sound() { return *m_sound; }
    ProTab &pro() { return *m_pro; }
    bool cancelMouse() { return cancelFrame() || m_timeline->cancel(); }        // Esc: отменить начатое мышью
    SpeedPopup *speedPopup() const { return m_speedPopup; }
    NameDialog *nameDialog() const { return m_nameDialog; }
    bool autokey() const { return m_autokey; }
    std::function<QString()> pickCube;         // файл готового цвета; автотест подставляет своё
    std::function<QString(const QString &was)> pickReplace;    // «Заменить»; автотест подставляет своё
    DecorTab &decor() { return *m_decor; }
    CleanTab &clean() { return *m_clean; }
    CleanTab::Pen maskPen() const { return m_maskPen; }
    CleanTab::Pull maskPull() const { return m_maskPull; }
    PenBar *penBar() const { return m_penBar; }
    void setPencil(bool on);
    bool pencil() const { return m_pencil; }
    CoverWindow *coverWindow() const { return m_chat; }
    std::function<QStringList()> pickPictures;                 // «Картинка»; автотест подставляет свои
    std::function<QString()> pickCover;                        // «Своя картинка»
    OneWindow *oneWindow() const { return m_one; }
    FxWindow *fxWindow(const core::Id &owner, int id) const { const auto i = m_fx.find({owner, id}); return i == m_fx.end() ? nullptr : i->second.data(); }
    // «Собрать проект», архив с проектом, пропавшие файлы
    void collect();
    QSet<QString> m_unpacking;                 // эти архивы уже распаковываются
    void openArchive(const QString &zip);
    void openCalm(const QString &file);
    void lookForLost(bool opening, std::function<void()> after = {});            // нет всех на месте — окно со списком
    CollectWindow *collectWindow() const { return m_collect; }
    MissingWindow *missingWindow() const { return m_missing; }
    std::function<QString(const QString &now)> pickCollect;    // окна Windows; автотест подставляет свои
    std::function<QString()> pickLostFolder;
    std::function<QString(const QString &was)> pickLost;
    std::function<QStringList()> pickSubs;       // окно «Загрузить субтитры»
    std::function<std::pair<QString, bool>(const QString &name)> pickSubsSave;     // «Сохранить субтитры»; правда — .vtt
    void loadSubs(const QStringList &files, std::function<core::Added()> with = {});
    void saveSubs();
    void autosubs();                          // «Автосубтитры»: проверить, скачать нужное, распознать
    std::function<neuro::Ears()> ears;        // чем распознавать; автотест подставляет своё
    std::function<neuro::VoiceNet()> voices;  // чем узнавать голоса; автотест подставляет своё
    // «Отделить голос от музыки». Чем искать голос: автотест подставляет своё. Ложь — остановлено
    struct VoiceMade { bool gpu = false, cpu = false, fellBack = false; };
    using VoiceTool = std::function<bool(std::int64_t length, const sound::SplitRead &, const sound::SplitWrite &, const std::function<void(double)> &progress, std::stop_token, VoiceMade &)>;
    void fitScene(const core::SoundPick &pick);                    // открыть «Подогнать под сцену»
    SceneWindow *sceneWindow() const { return m_sceneWindow; }     // «Подогнать под сцену», для проверок
    std::function<VoiceTool()> splitter;
    std::function<VoiceTool(core::Cleaner)> cleaner;                            // «Чистка голоса»; автотест подставляет свою
    BetterWindow *betterWindow() const { return m_betterWindow; }  // «Улучшить голос», для проверок
    void splitSounds(const std::vector<core::Id> &clips, bool track);
    Question *splitQuestion() const { return m_splitQuestion; }
    void nameVoices();                        // «Определить в готовых субтитрах»
    bool canName() const;                     // есть незапертые реплики и звук
    std::function<neuro::Tongue()> tongue;    // чем переводить без интернета; автотест подставляет своё
    std::function<player::Paints::Net()> paintNet;             // то же для «Хорошо»
    std::function<player::Paints::Best()> bestNet;             // и для «Максимума»: видеокарта тогда любая
    player::Paints &paints() { return *m_paints; }
    std::function<player::Fills::Net()> fillNet;               // чем стирать; автотест подставляет своё
    std::function<neuro::FormNet()> formNet;  // чем искать форму предмета; автотест подставляет своё
    std::function<neuro::DotNet()> dotNet;    // чем вести точки; автотест подставляет своё
    std::function<neuro::Sight()> sight;      // чем читать текст с кадра; автотест подставляет своё
    void readFrame();                         // «Прочитать текст в рамке…»: дальше ждём рамку на видео
    bool framing() const { return m_frameBox.has_value(); }
    void findBurned();                        // «Найти вшитые субтитры»
    class BurnWindow *burnWindow() const { return m_burn; }
    std::optional<core::Part> burnField() const;       // где искать; пусто — окна нет или ещё не обвели
    hear::Wire wire;                          // сеть сервисов
    double serviceSecond = 1000;              // автотест ждёт сервис быстрее
    QString asrWhere() const;                 // «here», «groq», «assemblyai»
    void chooseAsr(const QString &where);
    void askKey(const QString &service, std::function<void()> then);      // окно «Ключ…»; сохранённый ключ выбирает этот сервис
    KeyWindow *keyWindow() const { return m_keyWindow; }
    void translate();                         // «Перевести»: выбор способа; открыт чат — он выходит вперёд
    TranslateWindow *translateWindow() const { return m_translateWindow; }
    ChatWindow *translateChatWindow() const { return m_translateChat; }
    void addCue();
    void addCueAt(std::int64_t at, const core::Id &lane);     // lane — на какую дорожку, если там свободно
    CueList *cueList() const { return m_cues; }
    QList<MenuItem> cueMenu(const core::Id &id);
    void editOriginal(const core::Id &id);                     // правится только английский текст реплики
    QList<MenuItem> originalMenu(const core::Id &id); // правая кнопка по реплике в списке
    QList<MenuItem> subsMenu();                  // «Автосубтитры ▾»
    Question *subsQuestion() const { return m_subsQuestion; }
    SubsInWindow *subsInWindow() const { return m_subsIn; }
    ProCue *look() const { return m_look; }
    KeyFilter &keyFilter() { return m_keys; }
    TextCheck &text() { return *m_text; }
    void openSpelling();                      // окно «Проверка текста»
    SpellWindow *spellWindow() const { return m_spell; }
    void openText(const core::Id &id, bool lane);
    void editOnLane(const core::Id &id);       // текст правится прямо на таймлайне, поверх реплики
    class CueField *typing() const;            // поле, в котором сейчас правят реплику
    void showLetters();                        // панель справа — о выделенных буквах
    bool m_textLane = false;                   // поле — на таймлайне, а не на видео
    CueEditor *videoText() const;             // открытая правка на видео
    void editOnVideo(const core::Id &id);
    MenuItem formItem(const core::Id &id);
    QList<MenuItem> captionMenu(const core::Id &id);
    void setForming(const core::Id &id, Forming f);
    const core::Project &penShown() const { return m_penShown; }
    Forming forming() const { return m_forming; }
    class FormBar *formBar() const { return m_formBar; }
    std::function<QStringList()> pickFiles;      // окно «Импорт»; автотест подставляет своё
    DropCover *dropCover() const { return m_drop; }
    TimelinePanel *timeline() const { return m_timeline; }
    bool floating(Panel p) const { return m_panel[int(p)].floating; }
    bool hiddenPanel(Panel p) const { return m_panel[int(p)].hidden; }
    void detach(Panel p, const QRect &where = {});  // where — место содержимого на экране, точки
    void dock(Panel p);
    void setPanelVisible(Panel p, bool on);
    void resetPanels();
    int panelTopAt(const QPoint &global) const;  // у чьего верхнего края эта точка; −1 — ни у чьего
    QRect home(Panel p) const;  // где панель стоит, когда она в главном окне

    void setPreviewFull(bool on);
    QWidget *fullBar() const { return m_fullBar; }
    void fullWheel(double turn);              // громкость колесом в полном экране
    bool previewFull() const { return m_fullWindow != nullptr; }
    void raiseFromOther();  // вторая копия программы попросила показать окно
    void openFromOther(const QString &file);  // …и открыть файл: когда закроются вопросы
    bool closing() const { return m_quit; }
    Updates &updates() { return *m_updates; }
    void openNews();
    void openAbout();
    // Гайд, guidework.cpp
    // Перенос из старого LasSubbik, oldwork.cpp
    void offerOld();                                           // программа запущена впервые: старая нашлась — плашка
    void takeOldAsked();                                       // «Настройки → Из старого LasSubbik»
    static std::filesystem::path oldProgram();                 // папка старой программы; пусто — не нашлась. Не из потока окна
    std::function<std::filesystem::path()> findOld;            // автотест подставляет свои
    std::function<QString()> pickOld;
    // «Просмотр на втором мониторе», secondwork.cpp
    void setSecond(QScreen *to);                               // пусто — убрать
    SecondView *second() const { return m_second; }
    CardWindow *cardWindow() const { return m_cardWindow; }
    QList<MenuItem> secondMenu();
    QWidget *dropFrom = nullptr;               // с какой оторванной панели пришло перетаскивание
    std::function<QList<QScreen *>()> screens;                 // автотест подставляет свои
    void openGuide(int chapter = -1);                          // −1 — где остановились
    void allowGuides();                                        // программа запущена: главы открываются сами при первом заходе
    GuideWindow *guide() const { return m_guide; }
    GuideLight *guideLight() const { return m_light; }
    void restartToUpdate();  // «Перезапустить» в плашке обновления
    NewsWindow *newsWindow() const { return m_news; }
    AboutWindow *aboutWindow() const { return m_about; }
    LicensesWindow *licensesWindow() const { return m_licenses; }
    PendingWindow *pendingWindow() const { return m_pendingWindow; }

    // Полоска отрыва и рамка под мышью — для автотеста
    QWidget *grip() const { return m_grip; }
    QWidget *ghost() const { return m_ghost; }

protected:
    void resizeEvent(QResizeEvent *e) override;
    void paintEvent(QPaintEvent *) override;
    void closeEvent(QCloseEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragMoveEvent(QDragMoveEvent *e) override;
    void dragLeaveEvent(QDragLeaveEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    bool event(QEvent *e) override;
    void timerEvent(QTimerEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;
    QSize minimumPoints() const override { return {core::kMinWidth, core::kMinHeight}; }

private:
    struct Slot {
        QWidget *widget = nullptr;
        PanelWindow *window = nullptr;
        bool floating = false, hidden = false;
        FrameWindow::Place place;
    };
    void makeCommands();
    void makeTop();
    void makeWorkspace(const QString &data);
    void projectChanged();
    void showWorks();
    std::uint64_t storeLimit() const;
    void placeStore();
    void placeData();
    std::pair<core::Id, std::filesystem::path> m_dataOf;   // чья папка данных сейчас у звука
    std::filesystem::path m_storeAt;              // где сейчас кэш просмотра
    void setEditing(bool on);
    void showStart();
    QList<MenuItem> recentMenu();
    void quit();
    void makePlayer();
    void arrange();
    core::LayoutIn layoutIn() const;
    QString panelTitle(Panel p) const;
    void watchGrip();
    void hideGrip();
    void dragPanel(const QPoint &global);
    void endDrag(bool cancel);
    void windowMoving(Panel p);
    void windowDropped(Panel p);
    void showGhost(const QRect &global, const QString &title, bool target);
    void savePlaces();
    void loadPlaces();
    void loadPanels(const QJsonObject &all);
    void settingChanged(const QString &key);
    void makeUpdates();
    void updateReady();
    void restartNow();
    void moveHome(const core::fs::path &to);
    void refreshPanels();

    engine::Engine &m_engine;
    Settings &m_settings;
    Player *m_player = nullptr;
    void makeSubs();
    void showSubs();                          // список реплик слева
    CueList *m_cues = nullptr;
    core::Project m_cuesOf;                   // что в нём уже показано
    bool m_cuesAgain = false;                  // сменились настройки списка
    core::Id m_cuesIn;
    QString subsFolder() const;
    QString firstVideo() const;
    QPointer<Question> m_subsQuestion;
    struct Listening;
    std::weak_ptr<Listening> m_listening;     // идёт распознавание
    std::shared_ptr<neuro::Bench> m_bench;
    std::shared_ptr<neuro::SharpEye> m_eye;  // SAM 3; пусто — ещё не понадобилась
    // seen — кто ответил, когда SAM 3 не смотрела: 1 — видеокарта, 0 — процессор, −1 — никто
    neuro::FormLook formLook(std::shared_ptr<std::atomic<int>> seen = {});   // чем смотреть на один кадр: SAM 3, если скачана, и EdgeTAM за ней
    // «Стереть» (erasework.cpp)
    struct EraseSpeed;
    std::shared_ptr<EraseSpeed> m_eraseSpeed;
    std::shared_ptr<player::Fills> m_fills;
    std::shared_ptr<neuro::Bench> m_eraseBench;
    // «Хорошо»: куски считаются в фоне
    std::shared_ptr<player::Paints> m_paints;
    std::shared_ptr<neuro::Bench> m_paintBench;
    int m_paintTask = 0;                      // строка в полоске задач
    std::atomic<bool> m_paintAsked{false}, m_bestAsked{false}, m_paintNews{false};
    void makePainter();
    void lookPainter();
    void placePaints();                       // где лежат готовые куски
    void showPaint();
    void holdPaint();                         // видеокарта нужна другим
    void sweepPaints();
    bool canPaint() const;                    // нейросеть есть или её можно скачать, и она не отказала
    bool canRefine() const;                   // то же про «Максимум»; ему нужна NVIDIA от 12 ГБ
    bool goodByDefault() const;
    std::atomic<bool> m_eraseAsked{false};    // скачать уже предлагали
    bool m_erasing = false;                   // считается кадр под курсором
    void makeErase();
    void lookEraser();
    void offerEraser();
    bool needEraser(const core::Project &p, std::int64_t from, std::int64_t to, const Library::Wanted &w);
    double eraseSeconds(const core::Project &p, const core::RenderSpan &s);
    void takeFrame(const core::Project &p, std::int64_t at, const QString &file);
    void makeAutosubs();
    struct Folder;                            // папка данных проекта: во время работы её может перенести сохранение
    std::weak_ptr<Folder> m_folder;
    std::shared_ptr<Folder> dataPlace();
    static neuro::Keep keepOf(const std::shared_ptr<Folder> &f);
    struct Splitting;
    std::weak_ptr<Splitting> m_splitting;     // отделяется голос
    std::shared_ptr<neuro::Bench> m_splitBench;
    QPointer<Question> m_splitQuestion;
    void makeSplit();
    void startSplit(const std::vector<core::Id> &clips, bool many);
    void splitDone(Splitting &l);
    struct Naming;
    std::weak_ptr<Naming> m_naming;           // определяются говорящие
    void startNaming();
    void voicesNamed(const Naming &l);
    void needModels(const QString &where, bool who, std::function<void()> run);
    bool m_skipWords = false, m_skipWho = false;               // с сервисом: модели нет — без уточнения времени слов и без имён
    void listen(const QString &where, std::vector<core::HeardClip> only = {}, const core::Id &into = {});
    void failedOnline(const Listening &l, const core::Id &track, const QString &part);
    QPointer<KeyWindow> m_keyWindow;
    struct Translating;
    std::weak_ptr<Translating> m_translating; // идёт перевод
    struct ReadingFrame;
    struct FrameBox { std::optional<core::Spot> from, to; core::Id cut{}; };       // точки кадра проекта; cut — обводят предмет на этой картинке
    std::weak_ptr<ReadingFrame> m_readingFrame;
    std::optional<FrameBox> m_frameBox;       // обводят место с текстом
    bool stopFrameBox();
    std::int64_t frameSeen() const;
    void frameBoxPull(const QPointF &px, bool begin);
    void frameBoxDrop(const QPointF &px);
    void readBox(const core::Part &box);
    static void read(ReadingFrame &l, const neuro::Sight &see, neuro::Bench &bench, TaskControl &c);
    void frameRead(ReadingFrame &l);
    MenuItem readItem();
    struct Burning;
    struct BurnPull { std::optional<core::Part> was; core::Spot from; bool whole = false; };       // from — откуда тянут, доли кадра
    std::weak_ptr<Burning> m_burning;         // идёт поиск вшитых субтитров
    class BurnWindow *m_burn = nullptr;
    std::unique_ptr<struct BurnSetup> m_burnSetup;     // выбранное в прошлый раз, до закрытия программы
    std::pair<core::Id, core::Id> m_burnOf;   // проект и составной клип, где открыли окно
    std::optional<core::Part> m_burnBox;
    std::optional<BurnPull> m_burnPull;
    void makeBurned();
    void checkBurned();
    bool refuseBurned();
    core::Project burnedView(bool &lost) const;
    bool videoUnder(const core::Part &box);
    bool dropBurnBox();
    int burnHit(const QPointF &px) const;
    core::Spot burnSpot(const QPointF &px) const;
    void pressBurn(const QPointF &px);
    void pullBurn(const QPointF &px);
    void dropBurn(const QPointF &px);
    QCursor overBurn(const QPointF &px) const;
    void startBurned(const core::Part &region, const core::BurnedLook &look);
    void burnedFound(const Burning &l, bool stopped);
    QPointer<TranslateWindow> m_translateWindow;
    QPointer<ChatWindow> m_translateChat;
    core::Id m_chatProject;
    void translateChat(bool gemini, const std::set<core::Id> &only);
    void translateDeepl(const std::set<core::Id> &only);
    void translateHere(const std::set<core::Id> &only = {});          // only — пусто: все
    std::shared_ptr<Translating> beginTranslate(const std::set<core::Id> &only = {});
    void putTyped(core::Project &p) const;     // текст открытого поля — в копию проекта
    void writeOpen();                          // то же, но поле остаётся открытым
    void settleField(bool keep);               // набранное в поле с числом или текстом — в проект; keep — курсор остаётся в нём
    void closeText();                          // записать открытую правку реплики, где бы она ни шла
    void runTranslate(const std::shared_ptr<Translating> &l, bool gpu, std::function<void(TaskControl &)> work);
    void translatedBy(const Translating &l, bool stopped);
    bool keepChat(std::function<void()> again);
    core::Project viewAt(const core::Id &at) const;       // открытое на таймлайне тогда, даже если сейчас открыто другое
    bool editAt(const core::Id &at, core::Project p, const QString &title);
    void heard(const Listening &l, bool stopped);
    QPointer<SubsInWindow> m_subsIn;
    TextCheck *m_text = nullptr;              // проверка текста реплик
    QPointer<SpellWindow> m_spell;
    int m_spellTask = 0;
    void makeSpelling();
    void showErrors();                        // «3 ошибки» над списком
    void rememberWord(const QString &w);
    void checkText(bool all);
    ProCue *m_look = nullptr;                // правая панель «Субтитров»
    void makeLook();
    void makeFonts();
    void openFonts(LookTab *tab);             // окно «Шрифты» для этой панели
    void openWordFonts(CueField *field);      // для выделенных слов: без примерки
    void showFonts(FontWindow *w);
    bool m_cuesLive = false;                  // на видео — ещё не записанный текст
    // Субтитры внутри добавленных видео: спросить, достать, вставить от начала клипа
    void offerInside(const std::vector<subsin::Source> &videos, const core::Added &a);
    void takeInside(const subsin::Track &t, const core::Id &clip, std::int64_t at);
    DropCover *m_drop = nullptr;
    LoudFit *m_fit = nullptr;
    // Вкладка «Звук»
    SoundTab *m_sound = nullptr;
    core::SoundPick m_pick;
    core::Id m_soundTrack;                    // текущая звуковая дорожка: которой коснулись последней
    void makeSound();
    void showSound();
    // Вкладка «Профи»
    ProTab *m_pro = nullptr;
    QPointer<SpeedPopup> m_speedPopup;
    std::map<std::string, double> m_shapes;   // ширина на высоту картинки файла; 0 — ещё читается
    struct FramePress { QPointF px; core::GripHit hit; bool click = false; std::unique_ptr<core::PlaceDrag> drag; };   // click — нажали внутри уже выбранного
    std::optional<FramePress> m_press;
    bool m_gripping = false;                                   // выделение меняет щелчок по видео, а не таймлайн
    core::Id m_gripOf;                                         // картинка, сцепленная с видео: рамка у того, что взяли
    // Надпись на видео, captionwork.cpp
    struct CaptionPress { QPointF px; core::Id id; letters::CaptionHit hit; bool shift = false; std::unique_ptr<letters::CaptionDrag> drag; std::unique_ptr<letters::PictureDrag> shape{}; };      // shape — лист картинки
    std::optional<CaptionPress> m_caption;
    // «Тянуть углы» и «Тянуть сетку»
    Forming m_forming = Forming::None;
    core::Id m_formed;
    class FormBar *m_formBar = nullptr;
    void checkForming(const core::Project &p);                                 // надпись пропала или выбрали другую — готово
    void placeFormBar();
    std::optional<letters::Form> formOf(const core::Project &p, const core::Id &id);
    std::optional<letters::CaptionHit> formHit(const core::Project &p, const QPointF &px);
    static bool onMark(core::Project &p, const std::function<bool(core::Project &)> &f);
    void markMenu(const QPoint &global, const std::optional<QPointF> &px = {});     // px — щёлкнули по листу сетки
    core::FrameBox leanBox(const core::Project &p, const letters::Form &form) const;
    // Форма: у надписи и у картинки свои правила, а тянут одинаково
    bool leans(const core::Project &p, const core::Id &id) const;
    bool bent(const core::Project &p, const core::Id &id) const;
    static bool straighten(core::Project &p, const core::Id &id, bool mesh);
    void addFormPoint(const QPointF &px);                      // новая точка сетки под мышью: надпись, картинка, вотермарка
    bool freeOfKnot(const letters::CaptionHit &hit);
    MenuItem pointItem(const QPointF &px);
    void formGrips(const core::Project &p, engine::PreviewScene::Grips &g);    // углы или сетка того, чью форму тянут
    bool seeThrough(const core::Project &p, const core::Clip &c, std::int64_t at, const QPointF &px);          // здесь картинка прозрачная: щелчок достаётся тому, что под ней
    std::optional<core::FrameBox> clipBox(const core::Project &p, const core::Clip &c, std::int64_t at);       // рамка клипа на кадре; пусто — не видно
    core::Ride rideOfCue(const core::Project &p, const core::Id &id) const;
    QPointF toView(const letters::Point &q) const;                             // точка кадра — на экране
    bool changeForm(const std::function<bool(core::Project &)> &f, const char *title, const char *refused = nullptr);
    core::Id m_captionOver;                   // над какой надписью мышь
    std::optional<core::MaskLook> m_maskCopied;                // «Скопировать настройки» у маски
    void pasteMask(const std::vector<core::Id> &to);
    QList<MenuItem> maskPresets(const core::Id &from, const std::vector<core::Id> &to);
    std::optional<core::CueStyle> m_lookCopied;
    // Пресеты настроек, см. presetwork.cpp
    void linkPresets();
    QList<MenuItem> presetItems(core::PresetKind kind, const core::Id &from, const std::vector<core::Id> &to);
    void putPreset(const std::vector<core::Id> &to, core::PresetKind kind, const core::Json &set);
    std::optional<std::pair<core::PresetKind, core::Json>> m_presetCopied;
    bool m_lookPicture = false;                                // скопировано с картинки
    std::optional<std::pair<core::Picked, std::int64_t>> m_heldOn;      // что взяли мышью на видео и где стоял курсор времени
    QTimer m_panelLate;
    QElapsedTimer m_panelAt;                   // когда панель обновлялась во время тяги
    class VideoText *m_videoText = nullptr;
    QMetaObject::Connection m_textFocus;
    QBasicTimer m_textPlace;
    int m_nudge = 0;
    std::optional<letters::Shown> captionShown(const core::Project &p, const core::Id &id);
    core::FrameBox captionBox(const core::Project &p, const letters::Shown &s) const;
    std::pair<core::Id, letters::CaptionHit> captionAt(const QPointF &px);
    bool pictureForm() const;                                  // у картинки тянут углы или сетку
    bool captionTab() const;                                   // вкладка, где надпись берут мышью
    bool captionFirst(const QPointF &px);
    LookTab *lookNow() const;                                  // панель, в которой меняют вид надписи
    void makeCues();
    void captionGrips(const core::Project &p, engine::PreviewScene::Grips &g);
    bool pressCaption(const QPointF &px, Qt::KeyboardModifiers k);
    void pullCaption(const QPointF &px, Qt::KeyboardModifiers k);
    void dropCaption();
    bool nudgeClip(int dx, int dy, bool repeat);               // стрелки: картинки, а в «Профи» и видео
    bool nudgeMark(int dx, int dy, bool repeat);
    bool restPanel();                                          // панель справа пересчитана только что: пока тянут или идёт ролик, хватает 15 раз в секунду
    bool cancelCaption();
    std::optional<QCursor> overCaption(const QPointF &px, Qt::KeyboardModifiers k);
    bool twiceCaption(const QPointF &px);
    bool menuCaption(const QPointF &px, const QPoint &global);
    bool nudgeCaption(int dx, int dy, bool repeat);
    static QCursor turnCursor();
    void placeText();
    void backToText();                                         // клавиши — снова в правку текста
    bool m_textBack = false;
    void followTyped(const core::Project &p);                  // реплику, чей текст открыт, изменили со стороны
    core::RichText m_typedWas;                                 // какой она была в проекте
    core::Id m_typedOf;
    void finishText(bool write);
    void copyLook(const core::Id &id);
    void pasteLook();
    void pasteLook(const core::Picked &to);
    void askDrop(QWidget *owner, const core::Pending &p, std::function<void()> yes);       // «Не нужно»: переспросить
    void splitCue(const core::Id &id, std::size_t byte);
    void joinCue(const core::Id &id);
    void copyAbove();
    // Вкладка «Чистка кадра», cleanwork.cpp
    CleanTab *m_clean = nullptr;
    struct Drawn { core::MaskForm form = core::MaskForm::Rect; bool object = false; std::vector<core::Spot> dots; std::optional<core::Spot> from, to, next; };
    std::optional<Drawn> m_drawn;                              // рисуют новую маску; места — в точках кадра
    CleanTab::Pen m_maskPen = CleanTab::Pen::None;
    CleanTab::Pull m_maskPull = CleanTab::Pull::None;
    core::Id m_maskMain, m_maskOver, m_modeMask;               // текущая из выбранных; под мышью; чью форму правят карандашом и сеткой
    struct Stroke { bool cut = false; std::vector<core::Spot> dots; bool right = false; };
    std::optional<Stroke> m_stroke;
    std::optional<core::Spot> m_penLast, m_penAt;              // конец прошлого штриха; где кисть
    struct MaskPress { QPointF px; core::Id mask; core::MaskHit hit; bool click = false, on = false; std::unique_ptr<core::MaskDrag> drag; core::Project now; };
    std::optional<MaskPress> m_mask;
    std::unique_ptr<player::Still> m_smalls, m_colorShot;      // маленькие кадры списка; «Взять с видео»
    std::uint64_t m_smallsOf = 0, m_colorOf = 0;
    void makeClean();
    void showClean();
    void checkMaskModes();
    bool cleanTab() const;
    core::Spot spotAt(const QPointF &px) const;
    void setMaskDraw(std::optional<core::MaskForm> f, bool object = false);        // object — «По объекту»
    // «По объекту» и слежение, followwork.cpp
    struct Follow;
    std::shared_ptr<Follow> m_follow, m_object;                // идёт слежение или «Проверить на кадре»; ищется форма новой маски
    bool m_followShown = false, m_dotting = false;
    struct Trace { std::vector<core::Spot> line; std::int64_t since = 0; };
    std::optional<Trace> m_trace;                              // найденный контур прорисовывается
    QTimer m_traceTimer;
    void makeFollow();
    bool followed(const core::Id &mask) const;
    void followTick();
    void setDots(bool on);
    void pressDot(const QPointF &px, Qt::KeyboardModifiers k);
    std::shared_ptr<const core::Clip> followUnder(const core::Project &p, std::int64_t time, double order, const core::Spot &a, const core::Spot &b);
    void startFollow(bool back, bool test);
    void findObject(const core::Id &mask, const core::Spot &from, const core::Spot &to);
    void stopObject();
    void stopFollow();
    void checkObject();                                        // маску удалили — искать нечего
    void needFollow(std::shared_ptr<Follow> l, const QString &button);
    void runFollow(std::shared_ptr<Follow> l);
    bool followStale(const Follow &l, core::Project &now, bool &gone) const;
    bool watchingMasks() const;
    void followEnded(const Follow &l, bool stopped);
    void formFound(const Follow &l);
    bool putFollowed(const Follow &l, const core::Id &mask, core::Project p, const QString &title);
    bool followGrips(const core::Project &p, engine::PreviewScene::Grips &g) const;
    bool finishDraw();
    void setMaskPen(CleanTab::Pen pen);
    void setMaskPull(CleanTab::Pull pull);
    void showMasks(core::Project p);
    core::Project m_penShown;                                  // что сейчас на видео, пока в руках карандаш маски
    bool editMask(const char *title, const std::function<void(core::Project &)> &f);
    QString cleanHint() const;
    void cleanGrips(const core::Project &p, std::optional<engine::PreviewScene::Grips> &g);
    std::pair<core::Id, core::MaskHit> maskAt(const QPointF &px, const core::Id &below = {}) const;
    bool pressClean(const QPointF &px, Qt::KeyboardModifiers k, bool right);
    void pullClean(const QPointF &px, Qt::KeyboardModifiers k);
    void dropClean(const QPointF &px);
    bool cancelClean();
    std::optional<QCursor> overClean(const QPointF &px, Qt::KeyboardModifiers k);
    void leaveClean();
    bool twiceClean(const QPointF &px);
    void addMaskPoint(const QPointF &px);                      // новая точка сетки под мышью
    bool menuClean(const QPointF &px, const QPoint &global);
    void maskMenu(const QPoint &global, bool list, const std::optional<QPointF> &px = {});
    bool nudgeMask(int dx, int dy, bool repeat);
    bool cleanKey(const core::Key &k);
    void takeMaskColor(const QPointF &px);
    // Вкладка «Оформление», decorwork.cpp
    DecorTab *m_decor = nullptr;
    PenBar *m_penBar = nullptr;
    bool m_pencil = false;                                     // включён карандаш или ластик
    struct InkPress { core::Project now; core::Dot from, last; core::Stroke stroke; core::Inked put; bool changed = false; };
    std::optional<InkPress> m_ink;                             // ведут штрих, фигуру или ластик
    std::optional<QPointF> m_ring;                             // круг ластика, доли кадра
    struct InkShift { QPointF px; core::InkHit hit; core::Project now; bool on = false; };
    std::optional<InkShift> m_shift;                           // рисунок без карандаша: перенос и размер
    struct MarkPress { QPointF px; letters::CaptionHit hit; std::unique_ptr<letters::CaptionDrag> drag; double far_ = 1; QPointF middle; core::Project now; bool on = false;  bool shift = false; };
    std::optional<MarkPress> m_markPress;
    bool m_markOver = false;
    bool m_coverBusy = false;
    QString takeBlocked() const;                               // почему кадр сейчас не взять; пусто — можно
    // «Сохранить кадр…»: пауза, имя и папка, потом кадр собирается и пишется в стороне
    void saveFrame();
    void writeFrame(const core::Project &p, std::int64_t at, const QString &file);
    std::vector<std::shared_ptr<player::Still>> m_savers;
    void cardFrame();                                          // кадр для карточки проекта на стартовом экране
    std::unique_ptr<player::Still> m_cardShot;
    std::uint64_t m_cardOf = 0;
    std::unique_ptr<player::Still> m_frames;                   // кадр целиком: обложка
    std::uint64_t m_framesOf = 0;
    QPointer<CoverWindow> m_chat;
    void makeDecor();
    void showDecor();
    void showBin();
    QString penHint() const;
    core::Dot dotAt(const QPointF &px) const;
    QPointF inFrame(const QPointF &px) const;                  // точка кадра проекта
    bool pressInk(const QPointF &px, Qt::KeyboardModifiers k);
    void pullInk(const QPointF &px, Qt::KeyboardModifiers k);
    void dropInk(const QPointF &px);
    void overInk(const QPointF &px);
    bool inkTab() const;
    core::InkHit inkAt(const QPointF &px);
    std::optional<letters::Shown> markShown(const core::Project &p);
    letters::CaptionHit markHit(const QPointF &px);
    void decorGrips(const core::Project &p, std::optional<engine::PreviewScene::Grips> &g);
    bool pressDecor(const QPointF &px, Qt::KeyboardModifiers k);
    bool pullDecor(const QPointF &px, Qt::KeyboardModifiers k);
    bool dropDecor();
    bool cancelDecor();
    std::optional<QCursor> overDecor(const QPointF &px, Qt::KeyboardModifiers k);
    bool menuDecor(const QPointF &px, const QPoint &global);
    void inkMenu(const core::Id &id, const QPoint &global);
    std::vector<core::Id> alongside(const core::Project &p, const core::Id &id);       // выделены вместе с ним и того же вида: видны сейчас и не заперты
    bool shiftClips(core::Project &p, int dx, int dy, bool &pictures);
    enum class CutCan { No, Cut, Return, Busy, Locked };
    CutCan cutCan() const;                     // «Убрать фон» у выделенных картинок
    MenuItem cutItem();
    void cutBack();
    struct CutJob;
    void runCuts(std::shared_ptr<std::vector<CutJob>> jobs, std::function<void(CutJob &)> work);       // work — в стороне; готовое — одним шагом отмены
    void aimCut(const core::Id &clip);        // фон пёстрый: ждать щелчок по предмету или рамку
    void cutAround(const core::Id &clip, const core::Spot &from, const core::Spot &to, bool click);
    void aimBox(const core::Id &cut);
    bool m_cutting = false, m_checkingCuts = false;
    std::set<std::string> m_cutsTold;                          // об этих сменах исходника уже сказали
    bool nudgeInk(int dx, int dy, bool repeat);
    void coverFrame(bool chat);
    void openChat(const QImage &frame);
    void saveCover(const QImage &image, const std::string &name, bool own, std::function<void(bool)> done);
    void coverOwn();
    core::Project fontStage(const core::FontLater &l) const;   // шрифт знака меняют в его маленьком проекте
    void makePro();
    void showPro();
    double shapeOf(const core::Id &media);
    void knowShapes(std::function<void()> then);               // пропорции всех картинок и видео проекта
    core::FrameTools frameTools();
    core::Id gripClip() const;
    std::optional<core::FrameBox> gripBox(const core::Project &p);
    void showGrips(const core::Project &p);
    core::GripHit gripAt(const core::FrameBox &b, const QPointF &px) const;
    core::Id clipUnder(const QPointF &px);
    bool pressFrame(const QPointF &px, Qt::KeyboardModifiers k);
    bool leanable(Qt::KeyboardModifiers k) const;
    void pullFrame(const QPointF &px, Qt::KeyboardModifiers k);
    void dropFrame(const QPointF &px);
    bool cancelFrame();
    std::optional<QCursor> overFrame(const QPointF &px, Qt::KeyboardModifiers k);
    void changePace(const std::vector<core::Id> &clips, const ProTab::Change &f, bool drop, const QString &merge);
    void replaceClip(const core::Id &clip);
    // Составные клипы
    std::vector<core::Id> m_compTabs;         // открытые вкладки, по порядку
    std::pair<core::Id, core::Id> m_viewed;    // какой проект и что в нём было открыто
    std::map<core::Id, std::pair<std::int64_t, core::TimeView>> m_compPlaces;      // где стоял курсор и какой был вид; пустой номер — весь ролик
    QPointer<NameDialog> m_nameDialog;
    void makeCompounds();
    void foldPicked();
    void unpackCompounds(const std::vector<core::Id> &clips);
    void renameCompound(const core::Id &media);
    void openCompound(const core::Id &id, const core::Id &from = {});
    void closeCompound(const core::Id &id);
    void showCompounds();
    bool m_autokey = false;                   // «Запись ключей»
    void keyHere();                           // «Ключ на этом кадре»
    // «Взять с видео»: ждём щелчка по кадру
    struct Take { core::Id clip; int effect = 0; bool mask = false; };      // mask — цвет выбранных масок
    std::optional<Take> m_take;
    void stopTake();
    void takeColor(const QPointF &px);
    void askCube(std::function<void(const core::Media &)> done);
    std::map<std::string, bool> m_cubes;      // есть ли файл цвета на месте
    void measureFilm();
    // Разовые эффекты
    QPointer<OneWindow> m_one;
    OneListen *m_listen = nullptr;
    void makePlaces();                        // «Где звучит», «Чей голос», стык мест
    void tryPlace(const core::Project &p, const core::SoundPick &pick);
    void tryEnd();
    void tuneVoice(const core::SoundPick &pick);
    void showTune();                          // отмена и правки со стороны — в «Высоту голоса»
    QPointer<VoiceWindow> m_voiceWindow;
    core::SoundPick m_voicePick;
    bool m_trying = false;
    struct Fitting;                           // «Подогнать под сцену»
    void makeScene();
    void takeScene();
    void stepScene();
    void hearFitting();
    void showScene();
    core::Project withScene(core::Project p, const Fitting &f) const;
    std::shared_ptr<Fitting> m_fitting;
    struct Bettering;                         // «Улучшить голос»: открытое окно
    struct BetterTask;                        // и задача после «Применить»
    void makeBetter();
    bool hasCuda() const;                     // дополнение для NVIDIA скачано
    bool offerCuda(std::function<void()> then);
    bool hasCleaner(core::Cleaner c) const;   // эта «Чем чистить» скачана
    void betterVoice(const core::SoundPick &pick);
    void listenBetter();
    void settleBetter();
    void hearBetter();
    bool betterLive() const;                                   // слушают улучшенный голос, и он готов
    void playBetter();
    void tryClean();
    void cleanPiece(std::size_t i, core::Span at);
    std::int64_t betterPlace() const;
    void applyBetter();
    void betterDone(BetterTask &t);
    void showBetter();
    core::Project withBetter(core::Project p, bool after) const;
    std::shared_ptr<neuro::Bench> m_betterBench;
    std::shared_ptr<Bettering> m_bettering;
    std::weak_ptr<BetterTask> m_betterTask;
    QPointer<BetterWindow> m_betterWindow;
    QPointer<SceneWindow> m_sceneWindow;
    void openOne(const core::Id &clip, core::SoundEdit type, bool part);
    void applyOne(const core::Clip &was, const core::Media &media, const core::EditStep &step);
    void sayOne(sound::EditMade::Result r, core::SoundEdit type);
    // Окна эффектов: по одному на эффект
    std::map<std::pair<core::Id, int>, QPointer<FxWindow>> m_fx;
    bool fxShut(const core::Id &owner) const;
    void openFx(const core::Id &owner, int id);
    void showFx();                            // проект изменился: новые числа, пропавшие эффекты закрываются
    void learnNoise(const core::Id &owner, int id, bool on);
    // Плагины VST3
    void makePlugs();
    QList<MenuItem> pluginMenu(const std::function<void(const core::PluginUse &)> &add);
    void placePlug(const core::Id &owner, int id, bool move);      // окно плагина — под нашей полоской
    double m_lateSaid = -1e9;
    std::int64_t m_noiseFrom = -1;            // с какого места запоминается шум
    int m_fxTurn = 0;
    double m_fxTurned = 0;
    std::int64_t m_measuredAt = -1;           // при какой версии проекта меряли
    int m_importing = 0;
    QPointer<CollectWindow> m_collect;
    QPointer<MissingWindow> m_missing;
    void pack(std::shared_ptr<core::PackPlan> plan, const QString &name, const QString &to);
    void useFound(const std::map<std::string, std::string> &found);
    struct Reading;                           // файлы читаются, пока их ещё держат: отпустили — они уже готовы
    std::shared_ptr<Reading> read(const QStringList &files);
    std::shared_ptr<Reading> m_reading;
    void dragOver(const QPoint &global);
    QPoint m_dragAt;                          // где файлы держат сейчас
    std::int64_t m_placeBack = -1;            // где остановились в прошлый раз
    core::Project ownRecordings(core::Project part);
    void clearBuffer();
    std::map<std::string, std::pair<core::fs::path, core::fs::path>> m_away;    // записи из буфера обмена: файл и папка данных его проекта
    std::optional<core::TimeView> m_viewBack; // и каким был вид таймлайна
    Commands m_commands;
    KeyFilter m_keys{m_commands};
    ReportSender m_reports;
    const QString m_data;
    QTimer m_resend;
    QPointer<ReportWindow> m_reportWindow;
    QPointer<ComputerWindow> m_computerWindow;
    Messages *m_messages;
    HintBar *m_hint;
    Tasks *m_tasks;
    TaskStrip *m_strip;
    Library *m_library = nullptr;
    LightCopies *m_lights = nullptr;
    PluginCatalog *m_plugins = nullptr;
    VoiceOver *m_voice = nullptr;
    RecordButton *m_recordButton = nullptr;   // уже подключённая
    void makeVoice();
    void showVoice();                         // кнопка записи и подсказка внизу
    qint64 m_plugTurned = 0;                  // когда крутили в прошлый раз
    int m_plugStep = 0;
    Updates *m_updates = nullptr;
    int m_updateToast = 0, m_loadToast = 0;   // «готова» и «скачиваю» с процентами
    void updateLoading();                     // показать ход или поправить его
    bool m_updateWaits = false;               // плашка «готова» ждёт конца задач
    QPointer<NewsWindow> m_news;
    QPointer<AboutWindow> m_about;
    QPointer<GuideWindow> m_guide;
    QPointer<SecondView> m_second;
    QPointer<CardWindow> m_cardWindow;
    void tryCard();
    void takeOld(const std::filesystem::path &folder, bool first);
    QList<QScreen *> otherScreens() const;
    QPointer<GuideLight> m_light;
    bool m_guides = false;
    QTimer *m_guideWait = nullptr;
    void tryGuide(int chapter);
    void offerGuide();
    void seenGuide(Tab t);
    void guideFirst(bool on);
    void keepGuidePlace();
    QPointer<LicensesWindow> m_licenses;
    QPointer<PendingWindow> m_pendingWindow;
    std::vector<core::Pending> m_beforeUpdate;
    Notifier *m_notifier;
    std::string m_shownProject;               // чьи служебные файлы сейчас в работе
    std::array<Button *, 4> m_menuButtons{};
    std::array<Button *, kTabs> m_tabs{};
    QWidget *m_top;
    TabPlate *m_plate = nullptr;
    int m_timelineSaid = 0;                    // «Вырезано 4 с… Ctrl+Z вернёт»: отменили — сообщение уходит
    Label *m_project;
    QWidget *m_dot;
    Button *m_undo, *m_redo, *m_render;
    QPointer<Menu> m_menu;
    int m_menuIndex = -1;
    Tab m_tab = Tab::Subs;

    std::array<Slot, kPanels> m_panel;
    SidePanel *m_left, *m_right;
    EngineView *m_preview;
    TimelinePanel *m_timeline;
    QWidget *m_empty, *m_splitter;
    QWidget *m_sideSplit[2]{}, *m_stackSplit = nullptr;        // границы столбцов и блоков в столбце
    core::Arrangement m_arrangement;                           // где стоят блоки
    std::optional<core::Docked> dockSpot(Panel p) const;       // куда встанет блок под мышью
    std::optional<core::Docked> m_docking;
    void setArrangement(const core::Arrangement &a);
    QList<MenuItem> arrangeMenu();
    int m_timelineHeight = 0;

    QWidget *m_grip = nullptr, *m_ghost = nullptr, *m_shade = nullptr;
    QTimer m_watch;
    QElapsedTimer m_still;
    int m_gripPanel = -1, m_candidate = -1;
    bool m_pressed = false, m_dragging = false;
    QPoint m_pressAt;
    int m_target = -1;  // панель, которую вернёт отпущенная мышь

    Workspace *m_workspace = nullptr;
    StartScreen *m_start = nullptr;
    QPointer<HistoryWindow> m_history;
    QPointer<PersonWindow> m_people;
    FontShop *m_fonts = nullptr;
    QPointer<FontWindow> m_fontWindow;
    std::unique_ptr<player::Still> m_shots;                    // кадры для карточки шрифта
    std::uint64_t m_shotsOf = 0;
    // Шрифт качается, а нажали «Применить»: ляжет на те же надписи или слова сам
    struct Later { core::FontLater what; core::Id at; QPointer<FontWindow> window; };
    struct LaterWords { core::Id at, cue; QString font; QPointer<CueField> field; QString text; int from = 0, to = 0; QPointer<FontWindow> window; };
    std::vector<Later> m_later;
    std::vector<LaterWords> m_laterWords;
    QTimer m_laterTimer;
    void keepFonts();                          // проект изменился: кому шрифт сменили, тот больше не ждёт
    void giveFonts();                          // что докачалось и ждёт — применить, когда ничего не открыто и не тянут
    // «Рендер»
    struct RenderFiles;
    void makeRender();
    void showRender();
    void checkCard();
    QString renderBlocked() const;
    std::filesystem::path renderTemp() const;
    void checkRender(const RenderOrder &o);
    struct RenderAnswers;                      // на что уже согласились: второй раз не спрашивается
    struct RenderLacks;
    struct RenderRun;                          // снимок и настройки: живут, пока рендер можно повторить
    using AnswersPtr = std::shared_ptr<RenderAnswers>;
    void rememberRender(const RenderOrder &o);
    // Вопросы о файле и месте по одному, потом go. Уже отвеченные пропускаются
    void askPlace(QWidget *over, const struct RenderChecked &got, RenderOrder o, AnswersPtr a, std::function<void(const RenderOrder &)> go);
    // «Перед рендером»; спрашивать не о чем — сразу go. project зовётся заново после «Найти файлы…»
    void askLacks(std::function<core::Project()> project, const RenderOrder &o, AnswersPtr a, std::function<void()> go);
    void fetchThenRender(const RenderOrder &o, AnswersPtr a);
    void resumeRender(RenderOrder o, AnswersPtr a);
    void startRender(const RenderOrder &o, AnswersPtr a);
    bool agreeRender(std::shared_ptr<RenderRun> run, const std::vector<std::string> &names, std::stop_token stop);
    // Без пересжатия: сколько займёт картинка, взятая из исходника. Ответ — потом; пусто — нужен обычный рендер
    void lookOriginal(const core::RenderSetup &s, const core::RenderSpan &span, std::function<void(std::optional<double>)> done);
    bool fetchCoder(const core::RenderSetup &s, const Library::Wanted &w);        // правда — сначала надо скачать, потом позовётся w
    core::fs::path coderPath() const;          // ffmpeg.exe; пусто — не скачан
    std::optional<core::fs::path> fetchNow(std::stop_token stop);
    void whenFree(std::function<void()> f);    // открыт другой вопрос — подождать его
    QPointer<BeforeWindow> m_before;
    int m_renderTurn = 0;                      // скачивания ждёт только последний «Начать рендер»
    bool m_renderWaits = false;                // рендер ждёт ответа
    void runRender(std::shared_ptr<RenderRun> run);
    void renderDone(std::shared_ptr<RenderRun> run, const render::TakeResult &r, bool stopped);
    void renderFailed(std::shared_ptr<RenderRun> run, const QString &why, const QString &details);
    void retryRender(std::shared_ptr<RenderRun> run);
    void renderTick();
    void turnOffSoon();                        // ждёт задач, запущенных рукой
    void turnOff();
    void notify(const QString &title, const QString &text, bool error, bool download, qint64 ms);
    int renderTask() const;                    // 0 — рендер не идёт
    Taskbar m_taskbar{this};
    QPointer<OffWindow> m_offWindow;
    QTimer m_offTimer;
    QPointer<RenderWindow> m_renderWindow;
    QPointer<Question> m_renderQuestion;
    std::shared_ptr<RenderFiles> m_renderFiles;
    core::RenderCan m_renderCan;               // что умеет видеокарта
    std::stop_source m_originalStop;
    std::shared_ptr<std::atomic<int>> m_originalBusy = std::make_shared<std::atomic<int>>(0);
    bool m_renderKnown = false, m_renderChecks = false, m_renderPlayed = false;
    int m_renderTries = 0;
    QJsonObject m_renderPlace;                 // имя и прозрачный фон последнего рендера этого проекта
    QPointer<SettingsWindow> m_settingsWindow;
    QPointer<TransferWindow> m_transfer;
    bool m_editing = true, m_quit = false;

    FrameWindow *m_fullWindow = nullptr;
    QPointer<QWidget> m_fullHint, m_fullBar;
    bool m_built = false;                     // всё окно собрано: до этого размер может прийти раньше панелей
    bool m_fullTemp = false, m_loading = true;
};
