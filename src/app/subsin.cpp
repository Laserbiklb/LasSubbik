#include "subsin.h"
#include <QFileInfo>
#include <QKeyEvent>

using namespace theme;

namespace subsin {
namespace {
QString language(const std::string &code) {
    static const QHash<QString, const char *> names{
        {"eng", "lang.en"}, {"en", "lang.en"}, {"rus", "lang.ru"}, {"ru", "lang.ru"}, {"ukr", "lang.uk"}, {"uk", "lang.uk"}, {"jpn", "lang.ja"}, {"ja", "lang.ja"},
        {"ger", "lang.de"}, {"deu", "lang.de"}, {"de", "lang.de"}, {"fre", "lang.fr"}, {"fra", "lang.fr"}, {"fr", "lang.fr"}, {"spa", "lang.es"}, {"es", "lang.es"},
        {"chi", "lang.zh"}, {"zho", "lang.zh"}, {"zh", "lang.zh"}, {"kor", "lang.ko"}, {"ko", "lang.ko"}, {"ita", "lang.it"}, {"it", "lang.it"}, {"por", "lang.pt"}, {"pt", "lang.pt"}, {"pol", "lang.pl"}, {"pl", "lang.pl"}};
    const QString c = QString::fromStdString(code).trimmed();
    if (c.isEmpty() || c.compare(QStringLiteral("und"), Qt::CaseInsensitive) == 0) return {};
    const char *n = names.value(c.toLower());
    if (!n) return c;                              // незнакомый код — как есть
    const QString s = tx(n);
    return s.left(1).toUpper() + s.mid(1);
}
}  // namespace

std::vector<Track> tracks(const std::vector<Source> &videos) {
    int with = 0;
    for (const Source &v : videos) with += std::any_of(v.subs.begin(), v.subs.end(), [](const media::SubTrack &s) { return s.text; });
    std::vector<Track> r;
    for (const Source &v : videos) {
        for (const media::SubTrack &s : v.subs) {
            if (!s.text) continue;
            QStringList parts{language(s.language), QString::fromStdString(s.title).simplified()};
            parts.removeAll(QString());
            if (parts.isEmpty()) parts << tx("subs.in.track").arg(int(r.size()) + 1);
            parts << tx(s.ass ? "subs.in.styled" : "subs.in.text");
            QString name = parts.join(QStringLiteral(", "));
            if (with > 1) name = QFileInfo(v.path).fileName() + QStringLiteral(" — ") + name;
            r.push_back({v.path, s.stream, name});
        }
    }
    return r;
}

int pictures(const std::vector<Source> &videos) { int n = 0; for (const Source &v : videos) for (const media::SubTrack &s : v.subs) n += !s.text; return n; }
}  // namespace subsin

SubsInWindow::SubsInWindow(QWidget *owner, const QStringList &tracks, int pictures, std::function<void(int)> put)
    : Dialog(owner, tx("subs.in.title"), 440), m_put(std::move(put)) {
    const QRect b = body();
    const int x = b.left() + 20, w = b.width() - 40;
    int y = b.top() + kHeader + 4;
    auto *text = new Label(tx("subs.in.ask"), 13, 400, 0xffd2d2d2, this);
    text->setGeometry(x, y, w, 20);
    y += 20 + 12;
    m_list = new ComboBox(tx("subs.in.list"), tracks, 0, this);
    m_list->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_list->setGeometry(x, y, w, 28);
    y += 28;
    if (pictures) {
        m_note = new Label(tx("subs.in.pictures").arg(pictures), 13, 400, kGray, this);
        m_note->setWrap(1.5);
        const int h = m_note->heightForWidth(w);
        m_note->setGeometry(x, y + 12, w, h);
        y += 12 + h;
    }
    y += 18;
    m_no = new Button(Button::Normal, tx("subs.in.no"), {}, this);
    m_no->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_no->setPadding(11, 11);
    m_yes = new Button(Button::Primary, tx("subs.in.yes"), {}, this);
    m_yes->setFontSize(13, 600);
    m_yes->setGeometry(x + w - m_yes->sizeHint().width(), y, m_yes->sizeHint().width(), 28);
    m_no->setGeometry(m_yes->x() - 8 - m_no->sizeHint().width(), y, m_no->sizeHint().width(), 28);
    connect(m_no, &QAbstractButton::clicked, this, &QWidget::close);
    connect(m_yes, &QAbstractButton::clicked, this, [this] { const auto run = std::exchange(m_put, {}); const int i = m_list->current(); close(); if (run) run(i); });
    setBodyHeight(y + 28 + 18 - b.top());
}

void SubsInWindow::ask() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * 270 / 768.), qMax(0, o.height() - b.height()))}, true, true);
}

void SubsInWindow::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) (focusWidget() == m_no ? m_no : m_yes)->click();
    else Dialog::keyPressEvent(e);
}
