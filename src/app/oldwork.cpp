// «Перенести из старого LasSubbik»: найти, показать галочки, перенести. Лист WinPort. Старые файлы только читаются.
#include "mainwindow.h"
#include "oldsettings.h"
#include "options.h"
#include "settingsfile.h"
#include "settingspages.h"
#include <QDir>
#include <QFileDialog>
#include <QJsonDocument>
#include <QStandardPaths>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <wrl/client.h>

namespace {
using Microsoft::WRL::ComPtr;
constexpr wchar_t kExe[] = L"LasSubbik.exe";

QJsonValue plain(const core::Json &j) {
    const QByteArray t = "[" + QByteArray::fromStdString(j.dump()) + "]";
    return QJsonDocument::fromJson(t).array().at(0);
}
// Куда ведёт ярлык; пусто — не на старую программу. Сам ярлык не запускается и не чинится
std::filesystem::path target(IShellLinkW *link, IPersistFile *file, const std::filesystem::path &lnk) {
    wchar_t to[MAX_PATH]{};
    if (FAILED(file->Load(lnk.c_str(), STGM_READ)) || FAILED(link->GetPath(to, MAX_PATH, nullptr, SLGP_RAWPATH))) return {};
    wchar_t full[MAX_PATH]{};
    if (!ExpandEnvironmentStringsW(to, full, MAX_PATH)) return {};
    const std::filesystem::path p(full);
    return _wcsicmp(p.filename().c_str(), kExe) ? std::filesystem::path() : p;
}
bool there(const std::filesystem::path &folder) { std::error_code ec; return std::filesystem::is_regular_file(folder / L"settings.json", ec); }
}  // namespace

// Весь диск не обыскивается: ярлыки на рабочем столе, в «Пуске», на панели задач и запущенная программа
std::filesystem::path MainWindow::oldProgram() {
    namespace fs = std::filesystem;
    // Запущена сейчас
    if (const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); all != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W e{};
        e.dwSize = sizeof e;
        fs::path found;
        for (BOOL ok = Process32FirstW(all, &e); ok && found.empty(); ok = Process32NextW(all, &e)) {
            if (_wcsicmp(e.szExeFile, kExe)) continue;
            if (const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID)) {
                wchar_t path[MAX_PATH * 4]{};
                DWORD n = DWORD(std::size(path));
                if (QueryFullProcessImageNameW(p, 0, path, &n) && there(fs::path(path).parent_path())) found = fs::path(path).parent_path();
                CloseHandle(p);
            }
        }
        CloseHandle(all);
        if (!found.empty()) return found;
    }
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    fs::path found;
    {
        ComPtr<IShellLinkW> link;
        ComPtr<IPersistFile> file;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) && SUCCEEDED(link.As(&file))) {
            std::vector<std::pair<fs::path, bool>> places;     // папка и смотреть ли внутрь
            for (const auto &[id, deep] : {std::pair{FOLDERID_Desktop, false}, {FOLDERID_PublicDesktop, false}, {FOLDERID_Programs, true}, {FOLDERID_CommonPrograms, true}, {FOLDERID_UserPinned, true}}) {
                PWSTR p = nullptr;
                if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &p))) places.push_back({p, deep});
                CoTaskMemFree(p);
            }
            const auto look = [&](const auto &walk) {
                int left = 3000;                                   // «Пуск» бывает большим, но не бесконечным
                std::error_code ec;
                for (auto i = begin(walk); i != end(walk) && left-- > 0 && found.empty(); i.increment(ec)) {
                    if (ec) break;
                    if (_wcsicmp(i->path().extension().c_str(), L".lnk")) continue;
                    if (const fs::path exe = target(link.Get(), file.Get(), i->path()); !exe.empty() && there(exe.parent_path())) found = exe.parent_path();
                }
            };
            for (const auto &[folder, deep] : places) {
                std::error_code ec;
                if (deep) look(fs::recursive_directory_iterator(folder, fs::directory_options::skip_permission_denied, ec)); else look(fs::directory_iterator(folder, ec));
                if (!found.empty()) break;
            }
        }
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return found;
}

// Первый запуск: нашлась — плашка. Ответ запоминается
void MainWindow::offerOld() {
    if (m_settings.value(QStringLiteral("oldAsked")).toBool()) return;
    const auto to = std::make_shared<std::filesystem::path>();
    report::background(this, [to, find = findOld ? findOld : oldProgram] { *to = find(); }, [this, to] {
        const auto answered = [this] { m_settings.set(QStringLiteral("oldAsked"), true); };
        if (to->empty()) return answered();                    // старой нет: потом — только из настроек
        m_messages->show(core::MessageKind::Info, tx("old.found"), tx("old.found.text"), {{tx("old.take"), [this, answered, to] { answered(); takeOld(*to, true); }, {}}, {tx("old.no"), answered, {}}}, true);
    });
}

// Из настроек: не нашлась — папку показывает человек
void MainWindow::takeOldAsked() {
    const auto to = std::make_shared<std::filesystem::path>();
    report::background(this, [to, find = findOld ? findOld : oldProgram] { *to = find(); }, [this, to] {
        if (!to->empty()) return takeOld(*to, false);
        QWidget *owner = m_settingsWindow ? static_cast<QWidget *>(m_settingsWindow) : this;
        const QString s = pickOld ? pickOld() : QFileDialog::getExistingDirectory(owner, tx("old.pick"));
        if (!s.isEmpty()) takeOld(std::filesystem::path(QDir::toNativeSeparators(s).toStdWString()), false);
    });
}

void MainWindow::takeOld(const std::filesystem::path &folder, bool first) {
    if (m_transfer) return;
    struct Found { core::OldSettings s; QStringList fonts; bool good = false; };
    const auto f = std::make_shared<Found>();
    report::background(this, [f, folder] {
        std::string text;
        std::error_code ec;
        if (const auto size = std::filesystem::file_size(folder / L"settings.json", ec); ec || size > 50'000'000) return;
        f->good = core::readFile(folder / L"settings.json", text) == core::Error::None && core::oldSettings(text, f->s);
        for (std::filesystem::directory_iterator i(folder / L"fonts", ec), end; !ec && i != end; i.increment(ec)) {
            const QString e = QString::fromStdWString(i->path().extension().wstring()).toLower();
            if (e == u".ttf" || e == u".otf" || e == u".ttc" || e == u".otc") f->fonts << QDir::fromNativeSeparators(QString::fromStdWString(i->path().wstring()));
        }
    }, [this, f, first] {
        if (!f->good) return void(m_messages->show(core::MessageKind::Error, tx("old.bad"), tx("old.bad.text")));
        enum Part { Styles, Keys, Words, Fonts, Shelf, Colors, Prompts, Secrets, Other };
        const core::OldSettings &s = f->s;
        QList<Part> parts;
        QList<QPair<QString, bool>> items;
        const auto add = [&](bool there, Part p, const QString &t, bool on = true) { if (there) { parts << p; items << qMakePair(t, on); } };
        add(!s.styles.empty(), Styles, tx("old.styles").arg(s.styles.size()));
        add(!s.keys.empty(), Keys, tx("settings.keys"));
        add(!s.words.empty(), Words, tx("old.words").arg(s.words.size()));
        add(!f->fonts.isEmpty(), Fonts, tx("old.fonts").arg(f->fonts.size()));
        add(!s.fonts.favorites.empty() || !s.fonts.own.empty() || !s.fonts.recent.empty(), Shelf, tx("old.shelf"));
        add(!s.colors.empty(), Colors, tx("old.colors"));
        add(!s.promptTranslate.empty() || !s.promptCover.empty(), Prompts, tx("old.prompts"));
        add(!s.deepl.empty() || !s.groq.empty() || !s.assembly.empty(), Secrets, tx("old.keys"));
        add(true, Other, tx("old.other"), first);              // из настроек — снята: там уже своё
        QWidget *owner = m_settingsWindow ? static_cast<QWidget *>(m_settingsWindow) : this;
        const QString note = (s.styles.empty() ? QString() : tx("old.note.styles") + u'\n') + tx("old.note");
        m_transfer = new TransferWindow(owner, tx("old.title"), tx("old.lead"), items, note, tx("old.yes"), [this, f, parts](const QList<int> &which) {
            QSet<int> on;
            for (const int i : which) on << parts[i];
            const core::OldSettings &s = f->s;
            const auto say = std::make_shared<QStringList>();
            if (on.contains(Styles)) {
                std::vector<core::NamedStyle> own = LookTab::own(m_settings);
                std::map<std::string, std::string> renamed;
                *say << tx("old.took.styles").arg(core::addStyles(own, s.styles, tx("old.suffix").toStdString(), renamed));
                m_settings.set(QStringLiteral("cueStyles"), plain(core::toJson(own)));
                if (!s.freshStyle.empty() && m_settings.value(QStringLiteral("cueStyleNew")).toString().isEmpty()) {
                    const auto i = renamed.find(s.freshStyle);
                    m_settings.set(QStringLiteral("cueStyleNew"), QString::fromStdString(i == renamed.end() ? s.freshStyle : i->second));
                }
            }
            if (on.contains(Shelf) && m_fonts) m_fonts->change([&](core::FontShelf &x) { core::addShelf(x, s.fonts); });
            if (on.contains(Colors)) {
                QJsonArray a = m_settings.value(QStringLiteral("myColors")).toArray();
                QSet<QString> have;
                for (const QJsonValue &v : a) have << v.toString().toLower();
                for (const std::string &c : s.colors) if (const QString q = QString::fromStdString(c); !have.contains(q.toLower())) { a << q; have << q.toLower(); }
                m_settings.set(QStringLiteral("myColors"), a);
            }
            if (on.contains(Prompts)) {
                QJsonObject o = m_settings.value(QStringLiteral("prompts")).toObject();
                for (const auto &[name, text] : {std::pair{"translate", s.promptTranslate}, {"cover", s.promptCover}})
                    if (!text.empty() && o[QLatin1String(name)].toString().isEmpty()) o.insert(QLatin1String(name), QString::fromStdString(text).left(PromptField::kMax));
                if (!o.isEmpty()) m_settings.set(QStringLiteral("prompts"), o);
            }
            if (on.contains(Secrets)) {
                const std::pair<QLatin1String, const std::string *> all[] = {{QLatin1String("deepl"), &s.deepl}, {QLatin1String("groq"), &s.groq}, {QLatin1String("assemblyai"), &s.assembly}};
                for (const auto &x : all) if (!x.second->empty() && m_settings.secret(x.first).isEmpty()) m_settings.setSecret(x.first, QString::fromStdString(*x.second));
            }
            if (on.contains(Other)) {
                for (const auto &[name, v] : s.other.object()) {
                    if (name == "fontsRussian" || name == "fontsVideo") { if (m_fonts) m_fonts->change([russian = name == "fontsRussian", y = v.toBool()](core::FontShelf &x) { (russian ? x.russian : x.video) = y; }); continue; }
                    // Распознавание через сервис — только если его ключ уже здесь
                    if (name == "asrWhere" && v.toString() != "here" && m_settings.secret(QString::fromStdString(v.toString())).isEmpty()) continue;
                    m_settings.set(QString::fromStdString(name), plain(v));
                }
                if (m_penBar) m_penBar->load();
            }
            if (on.contains(Words)) {
                const QStringList was = WordsPage::words(m_settings);
                QStringList all = was;
                for (const std::string &w : s.words) if (all.size() < WordsPage::kMax) all << QString::fromStdString(w);
                all = WordsPage::clean(all);
                m_settings.set(QStringLiteral("dictionary"), QJsonArray::fromStringList(all));
                *say << tx("old.took.words").arg(qMax(0, int(all.size() - was.size())));
            }
            if (on.contains(Keys)) {
                core::KeyMap &map = m_commands.map();
                for (const auto &[id, keys] : s.keys) for (std::size_t i = core::KeyMap::kSlots; i-- > 0;) map.clear(id, i);
                for (const auto &[id, keys] : s.keys) for (std::size_t i = 0; i < keys.size(); ++i) if (const core::Key k = core::parseKey(keys[i]); core::keyAllowed(k)) map.assign(id, i, k);
                m_commands.apply();
                *say << tx("old.took.keys").arg(s.keys.size());
            }
            const auto over = [this, say](const QStringList &failed) {
                m_settings.saveSoon();
                m_messages->show(core::MessageKind::Done, tx("old.done"), say->isEmpty() ? QString() : say->join(QStringLiteral(", ")) + u'.');
                if (!failed.isEmpty()) m_messages->show(core::MessageKind::Error, tx("old.fonts.failed"), failed.join(QStringLiteral(", ")));
            };
            if (!on.contains(Fonts) || !m_fonts) return over({});
            m_fonts->takeQuiet(f->fonts, [say, over](int n, const QStringList &failed) { say->insert(qMin(1, int(say->size())), tx("old.took.fonts").arg(n)); over(failed); });
        });
        Button *no = m_transfer->no();
        no->setText(tx("old.no"));
        const int wide = no->sizeHint().width();
        no->setGeometry(no->geometry().right() + 1 - wide, no->y(), wide, no->height());
        m_transfer->ask();
    });
}
