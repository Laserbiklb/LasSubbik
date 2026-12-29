#include "keywindow.h"
#include "theme.h"
#include <QRegularExpression>

using namespace theme;

KeyWindow::KeyWindow(QWidget *owner, const QString &service, const QString &now) : Dialog(owner, tx(service == QLatin1String("groq") ? "set.key.groq" : "set.key.assembly"), 500) {
    const bool groq = service == QLatin1String("groq");
    const QRect b = body();
    const int x = b.left() + 20, w = 460;
    int y = b.top() + kHeader + 4;
    const auto text = [&](const QString &s, qreal px, QRgb color, qreal line) {
        auto *l = new Label(s, px, 400, color, this);
        l->setWrap(line);
        const int h = l->heightForWidth(w);
        l->setGeometry(x, y, w, h);
        y += h;
    };
    text(tx(groq ? "key.groq.what" : "key.assembly.what"), 13, 0xffd2d2d2, 1.5);
    y += 12;
    // Шаги: слова, ссылка, слова
    const auto step = [&](const char *before, const char *link, const char *after, const char *url) {
        auto *a = new Label(tx(before), 13, 400, kText, this);
        int at = x;
        a->setGeometry(at, y, a->sizeHint().width(), 17);
        at += a->sizeHint().width();
        if (link) {
            auto *l = new Button(Button::Link, tx(link), {}, this);
            l->setFontSize(13, 400);
            l->setPadding(0, 0);
            l->setGeometry(at + 4, y - 2, l->sizeHint().width(), 21);
            at += 4 + l->width();
            connect(l, &QAbstractButton::clicked, this, [this, u = QString::fromLatin1(url)] { if (openUrl) openUrl(u); });
            m_links << l;
            auto *c = new Label(tx(after), 13, 400, kText, this);
            c->setGeometry(at + (tx(after).startsWith(QLatin1Char('.')) ? 0 : 4), y, c->sizeHint().width(), 17);
        }
        y += 17 + 9;
    };
    if (groq) step("key.groq.1", "key.groq.1.link", "key.groq.1.end", "https://console.groq.com/keys");
    else step("key.assembly.1", "key.assembly.1.link", "key.assembly.1.end", "https://www.assemblyai.com/dashboard/get-started?product=tts");
    if (groq) step("key.groq.2", nullptr, nullptr, nullptr);
    else step("key.assembly.2", "key.assembly.2.link", "key.assembly.2.end", "https://www.assemblyai.com/dashboard/get-started?product=tts");
    step("key.3", nullptr, nullptr, nullptr);
    y += 12 - 9;
    m_field = new TextField(tx(groq ? "set.key.groq" : "set.key.assembly"), this);
    m_field->setPlaceholderText(tx(groq ? "set.key.groq.hint" : "set.key.hint"));
    m_field->setMaxLength(300);
    m_field->setText(now);
    m_field->setEchoMode(QLineEdit::Password);
    m_field->setGeometry(x, y, w, 28);
    y += 28 + 10;
    text(tx(groq ? "key.groq.note" : "key.assembly.note"), 12.5, kGray, 1.45);
    y += 18;
    m_ok = new Button(Button::Primary, tx("menu.save"), {}, this);
    m_ok->setFontSize(13, 600);
    m_cancel = new Button(Button::Normal, tx("cancel"), {}, this);
    m_cancel->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_cancel->setPadding(11, 11);
    const int a = m_ok->sizeHint().width(), c = m_cancel->sizeHint().width();
    m_ok->setGeometry(x + w - a, y, a, 28);
    m_cancel->setGeometry(x + w - a - 8 - c, y, c, 28);
    setBodyHeight(y + 28 + 18 - b.top());
    m_ok->setEnabled(!now.isEmpty());
    connect(m_field, &QLineEdit::textEdited, this, [this] { m_field->setEchoMode(QLineEdit::Normal); m_field->setError({}); });
    connect(m_field, &QLineEdit::textChanged, this, [this](const QString &t) { m_ok->setEnabled(!t.trimmed().isEmpty()); });
    connect(m_field, &QLineEdit::returnPressed, this, [this] { m_ok->click(); });
    connect(m_cancel, &QAbstractButton::clicked, this, [this] { close(); });
    connect(m_ok, &QAbstractButton::clicked, this, [this] {
        // Вместе с ключом часто копируются пробелы и перенос строки
        static const QRegularExpression spaces(QStringLiteral("\\s+"));
        const auto run = onKey;
        if (!run || run(m_field->text().remove(spaces))) close();
    });
}

void KeyWindow::ask() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * 200 / 768.), qMax(0, o.height() - b.height()))}, true, true);
    m_field->setFocus();
}
