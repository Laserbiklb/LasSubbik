#include "coverwindow.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QUrl>
#include <numeric>

using namespace theme;

QString CoverWindow::prompt(const QString &own, int width, int height) {
    const int k = std::max(1, std::gcd(width, height)), a = width / k, b = height / k;
    const QString size = QStringLiteral("%1×%2").arg(width).arg(height);
    return own.trimmed() + u'\n' + tx("chat.shape").arg(a > 32 || b > 32 ? size : QStringLiteral("%1:%2").arg(a).arg(b), size);
}

CoverWindow::CoverWindow(QWidget *owner, const QImage &frame, const QString &prompt) : Dialog(owner, tx("chat.title"), 560), m_frame(frame), m_prompt(prompt) {
    putImage = [](const QImage &i) {
        if (i.isNull()) return false;
        QGuiApplication::clipboard()->setImage(i);
        return true;
    };
    putText = [](const QString &t) { QGuiApplication::clipboard()->setText(t); };
    takeImage = []() -> QImage {
        const QMimeData *m = QGuiApplication::clipboard()->mimeData();
        if (!m) return {};
        // Картинку скопировали в Проводнике — это файл
        for (const QUrl &u : m->urls()) if (u.isLocalFile()) if (const QImage i(u.toLocalFile()); !i.isNull()) return i;
        return m->hasImage() ? qvariant_cast<QImage>(m->imageData()) : QImage();
    };
    const QRect b = body();
    int y = b.top() + kHeader + 4;
    m_picture = {b.left() + (b.width() - kPicture) / 2, y, kPicture, 200};
    y += 200 + 14;
    static constexpr const char *steps[] = {"chat.one", "chat.two", "chat.three"}, *names[] = {"chat.open", "chat.prompt", "chat.paste", "chat.again", "chat.close"};
    for (int i = 0; i < 5; ++i) {
        m_buttons[i] = new Button(i ? Button::Normal : Button::Primary, tx(names[i]), {}, this);
        if (!i) m_buttons[i]->setFontSize(13, 600); else m_buttons[i]->setFill(QColor(0x3d, 0x3d, 0x3d));
        m_buttons[i]->setPadding(11, 11);
    }
    for (int i = 0; i < 3; ++i) {
        m_lines[i] = y;
        m_steps[i] = new Label(tx(steps[i]), 13, 400, kText, this);
        m_steps[i]->setWrap(1.45);
        const int bw = m_buttons[i]->sizeHint().width(), w = b.width() - 40 - 14 - bw, h = qMax(28, m_steps[i]->heightForWidth(w));
        m_steps[i]->setGeometry(b.left() + 20, y + 10, w, h);
        m_buttons[i]->setGeometry(b.right() + 1 - 20 - bw, y + 10 + (h - 28) / 2, bw, 28);
        y += h + 19;
    }
    y += 10;
    m_status = new Label({}, 13, 400, kGray, this);
    m_status->setWrap(1.45);
    m_status->setGeometry(b.left() + 20, y, b.width() - 40, 19);
    y += 19 + 18;
    const int again = m_buttons[3]->sizeHint().width(), close_ = m_buttons[4]->sizeHint().width();
    m_buttons[3]->setGeometry(b.left() + 20, y, again, 28);
    m_buttons[4]->setGeometry(b.right() + 1 - 20 - close_, y, close_, 28);
    setBodyHeight(y + 28 + 18 - b.top());
    connect(m_buttons[0], &QAbstractButton::clicked, this, [this] { copyFrame(); if (onSite) onSite(); });
    connect(m_buttons[1], &QAbstractButton::clicked, this, [this] { putText(m_prompt); say("chat.prompted"); });
    connect(m_buttons[2], &QAbstractButton::clicked, this, [this] {
        if (m_busy) return;
        const QImage i = takeImage();
        if (i.isNull()) return say("chat.empty");
        m_busy = true;
        if (onPaste) onPaste(i, [this, w = QPointer<CoverWindow>(this)](bool good) { if (!w) return; m_busy = false; if (good) close(); else say("chat.unsaved"); });
    });
    connect(m_buttons[3], &QAbstractButton::clicked, this, [this] { copyFrame(); });
    connect(m_buttons[4], &QAbstractButton::clicked, this, [this] { close(); });
}

// Слова длиннее строки — окно выше, кнопки внизу едут
void CoverWindow::say(const char *text) {
    m_status->setText(tx(text));
    const int h = m_status->heightForWidth(m_status->width()), by = h - m_status->height();
    if (!by) return;
    m_status->resize(m_status->width(), h);
    for (int i : {3, 4}) m_buttons[i]->move(m_buttons[i]->x(), m_buttons[i]->y() + by);
    setBodyHeight(body().height() + by);
    update();
}

void CoverWindow::copyFrame() { say(putImage(m_frame) ? "chat.copied" : "chat.copy.failed"); }

void CoverWindow::ask() {
    copyFrame();
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qMax(0, (o.height() - b.height()) / 2)}, true, true);
}

void CoverWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QSizeF s = QSizeF(m_frame.size()).scaled(m_picture.size(), Qt::KeepAspectRatio);
    const QRectF r(QRectF(m_picture).center() - QPointF(s.width() / 2, s.height() / 2), s);
    QPainterPath c;
    c.addRoundedRect(r, 7, 7);
    p.setClipPath(c);
    p.drawImage(r, m_frame);
    p.setClipping(false);
    for (const int y : m_lines) p.fillRect(body().left() + 20, y, body().width() - 40, 1, QColor(0x3a, 0x3a, 0x3a));
}
