#include "settingsfile.h"
#include "settingspages.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>

using namespace theme;

namespace settingsfile {
namespace {
QString str(const char *s) { return QLatin1String(s); }
const char *const kNames[] = {"shortcuts", "dictionary", "prompts", "other", "layout"};
// Где стоят панели; место самого окна — нет: монитор у другого компьютера свой
constexpr const char *kPlaces[] = {"panels", "timelineHeight"};
}  // namespace

core::KeyMap::Saved keysFrom(const QJsonObject &o) {
    core::KeyMap::Saved r;
    for (auto i = o.begin(); i != o.end(); ++i) {
        if (!i->isArray()) continue;
        auto &v = r[i.key().toStdString()];
        for (const QJsonValue &k : i->toArray()) v.push_back(k.toString().toStdString());
    }
    return r;
}

QJsonObject keysTo(const core::KeyMap &m) {
    QJsonObject o;
    for (const auto &[id, keys] : m.saved()) {
        QJsonArray a;
        for (const std::string &k : keys) a << QString::fromStdString(k);
        o.insert(QString::fromStdString(id), a);
    }
    return o;
}

QByteArray pack(const Settings &s, const core::KeyMap &keys) {
    QJsonObject o{{"format", kFormat}, {"program", "LasSubbik 2"}, {"version", LAS_VERSION}}, other, layout;
    if (const QJsonObject k = keysTo(keys); !k.isEmpty()) o.insert(str(kNames[Keys]), k);
    if (const QStringList w = WordsPage::words(s); !w.isEmpty()) o.insert(str(kNames[Words]), QJsonArray::fromStringList(w));
    if (const QJsonObject p = s.value(str("prompts")).toObject(); !p.isEmpty()) o.insert(str(kNames[Prompts]), p);
    for (const Option &i : options()) other.insert(str(i.key), option(s, i.key));
    o.insert(str(kNames[Other]), other);
    for (const char *p : kPlaces) if (const QJsonValue v = s.value(str(p)); !v.isUndefined()) layout.insert(str(p), v);
    if (!layout.isEmpty()) o.insert(str(kNames[Panels]), layout);
    return QJsonDocument(o).toJson();
}

Read unpack(const QByteArray &file, QJsonObject &out) {
    const QJsonObject o = QJsonDocument::fromJson(file).object();
    const QJsonValue format = o["format"];
    if (!format.isDouble() || format.toInt() < 1 || o["program"].toString() != QLatin1String("LasSubbik 2")) return Read::Broken;
    if (format.toInt() > kFormat) return Read::Newer;
    out = {};
    if (const QJsonObject k = o[str(kNames[Keys])].toObject(); !k.isEmpty()) out.insert(str(kNames[Keys]), k);
    QStringList w;
    for (const QJsonValue &v : o[str(kNames[Words])].toArray()) if (w.size() < WordsPage::kMax) w << v.toString();
    if (w = WordsPage::clean(w); !w.isEmpty()) out.insert(str(kNames[Words]), QJsonArray::fromStringList(w));
    QJsonObject prompts, other, layout;
    for (const char *p : {"translate", "cover"})
        if (const QString t = o[str(kNames[Prompts])][str(p)].toString().left(PromptField::kMax); !t.trimmed().isEmpty()) prompts.insert(str(p), t);
    if (!prompts.isEmpty()) out.insert(str(kNames[Prompts]), prompts);
    for (const Option &i : options()) if (const QJsonValue v = o[str(kNames[Other])][str(i.key)]; v.type() == i.usual.type()) other.insert(str(i.key), v);
    if (!other.isEmpty()) out.insert(str(kNames[Other]), other);
    if (const QJsonValue p = o[str(kNames[Panels])][str(kPlaces[0])]; p.isObject()) layout.insert(str(kPlaces[0]), p);
    if (const QJsonValue h = o[str(kNames[Panels])][str(kPlaces[1])]; h.isDouble()) layout.insert(str(kPlaces[1]), h);
    if (!layout.isEmpty()) out.insert(str(kNames[Panels]), layout);
    return Read::Ok;
}

QList<Group> groups(const QJsonObject &p) { QList<Group> r; for (const Group g : {Keys, Words, Prompts, Other, Panels}) if (p.contains(str(kNames[g]))) r << g; return r; }

QString title(const QJsonObject &p, Group g) {
    switch (g) {
    case Keys: return tx("settings.keys");
    case Words: return tx("port.words").arg(p[str(kNames[Words])].toArray().size());
    case Prompts: return tx("settings.prompts");
    case Other: return tx("port.other");
    default: return tx("port.panels");
    }
}

Took apply(const QJsonObject &p, const QList<Group> &what, Settings &s, Commands &c) {
    Took t;
    for (const Group g : what) {
        const QJsonValue v = p[str(kNames[g])];
        if (g == Keys) {
            c.map().load(keysFrom(v.toObject()));
            t.keys = c.map().changedCount();
            c.apply();
        } else if (g == Words) {
            // Слова складываются с теми, что уже есть
            const QStringList was = WordsPage::words(s);
            const QSet<QString> have(was.begin(), was.end());
            QStringList all = was;
            for (const QJsonValue &w : v.toArray()) {
                if (have.contains(w.toString())) continue;
                if (all.size() >= WordsPage::kMax) { t.full = true; break; }
                all << w.toString();
                ++t.words;
            }
            if (t.words) s.set(str("dictionary"), QJsonArray::fromStringList(WordsPage::clean(all)));
        } else if (g == Prompts) {
            QJsonObject now = s.value(str("prompts")).toObject();
            const QJsonObject from = v.toObject();
            for (auto i = from.begin(); i != from.end(); ++i) now.insert(i.key(), *i);
            s.set(str("prompts"), now);
        } else {
            const QJsonObject from = v.toObject();
            for (auto i = from.begin(); i != from.end(); ++i) s.set(i.key(), *i);
        }
    }
    return t;
}
}  // namespace settingsfile

TransferWindow::TransferWindow(QWidget *owner, const QString &title, const QString &lead, const QList<QPair<QString, bool>> &items, const QString &note, const QString &yes, std::function<void(QList<int>)> run)
    : Dialog(owner, title, 480), m_run(std::move(run)) {
    const QRect b = body();
    int y = b.top() + kHeader + 4;
    auto *l = new Label(lead, 13, 400, 0xffd2d2d2, this);
    l->setWrap(1.5);
    l->setGeometry(b.left() + 20, y, b.width() - 40, l->heightForWidth(b.width() - 40));
    y += l->height() + 8;
    m_yes = new Button(Button::Primary, yes, {}, this);
    m_yes->setFontSize(13, 600);
    for (const auto &[text, on] : items) {
        auto *c = new CheckBox(text, this);
        c->setChecked(on);
        c->setGeometry(b.left() + 20, y, c->sizeHint().width(), 26);
        connect(c, &QAbstractButton::toggled, this, [this] { m_yes->setEnabled(std::any_of(m_checks.begin(), m_checks.end(), [](CheckBox *k) { return k->isChecked(); })); });
        m_checks << c;
        y += 26;
    }
    m_yes->setEnabled(std::any_of(m_checks.begin(), m_checks.end(), [](CheckBox *k) { return k->isChecked(); }));
    auto *n = new Label(note, 12.5, 400, kGray, this);
    n->setWrap(1.45);
    n->setGeometry(b.left() + 20, y + 10, b.width() - 40, n->heightForWidth(b.width() - 40));
    y += 10 + n->height() + 18;
    int x = b.right() + 1 - 20;
    m_no = cardButton(tx("cancel"), this);
    for (Button *k : {m_yes, m_no}) { const int w = k->sizeHint().width(); k->setGeometry(x - w, y, w, 28); x -= w + 8; }
    setTabOrder(m_no, m_yes);
    connect(m_yes, &QAbstractButton::clicked, this, [this] { accept(); });
    connect(m_no, &QAbstractButton::clicked, this, &QWidget::close);
    setBodyHeight(y + 28 + 18 - b.top());
}

void TransferWindow::ask() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qMax(0, (o.height() - b.height()) / 2)}, true, true);
}

void TransferWindow::accept() {
    QList<int> r;
    for (int i = 0; i < m_checks.size(); ++i) if (m_checks[i]->isChecked()) r << i;
    if (r.isEmpty()) return;
    const auto run = std::exchange(m_run, {});
    close();
    if (run) run(r);
}

void TransferWindow::keyPressEvent(QKeyEvent *e) {
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && focusWidget() != m_no) accept();
    else Dialog::keyPressEvent(e);
}
