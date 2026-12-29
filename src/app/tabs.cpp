#include "tabs.h"
#include "board.h"
#include "controls.h"
#include <QBoxLayout>
#include <cstring>
#include <QScrollArea>

using namespace theme;

namespace {
QBoxLayout *page(QWidget *&w) {
    w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(12, 10, 12, 10);
    v->setSpacing(6);
    return v;
}

QHBoxLayout *row(QBoxLayout *v, int gap) {
    auto *h = new QHBoxLayout;
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(gap);
    v->addLayout(h);
    return h;
}

template <class T> T *off(T *w) { w->setNotReady(); return w; }

// Кнопка без слов: в подсказке — что это и что она ещё не готова
Button *offIcon(Button *b, const QString &name) {
    b->setNotReady();
    b->setAccessibleName(name);
    b->setToolTip(tx("not.ready.named").arg(name));
    return b;
}

QHBoxLayout *setting(QBoxLayout *v, const QString &name, int gap = 8) {
    auto *h = row(v, gap);
    auto *l = new Label(name, 13, 400, kGray);
    l->setFixedSize(80, 28);
    l->setObjectName(QStringLiteral("name"));
    h->addWidget(l);
    return h;
}

class Line : public QWidget {
public:
    Line() { setFixedHeight(9); }

protected:
    void paintEvent(QPaintEvent *) override { QPainter(this).fillRect(0, 4, width(), 1, QColor(kLine)); }
};

// Заголовок и пояснение посередине пустой панели
QVBoxLayout *middle(QBoxLayout *v, const QString &title, const QString &text, int side, int bottom) {
    auto *m = new QVBoxLayout;
    m->setContentsMargins(side, 0, side, bottom);
    m->setSpacing(8);
    m->addStretch();
    if (!title.isEmpty()) {
        auto *t = new Label(title, 14, 600);
        t->setAlignment(Qt::AlignCenter);
        m->addWidget(t);
    }
    auto *l = new Label(text, 13, 400, kGray);
    l->setAlignment(Qt::AlignCenter);
    l->setWrap(1.45);
    m->addWidget(l);
    v->addLayout(m, 1);
    return m;
}

QWidget *hintOnly(const QString &text) {
    QWidget *w;
    middle(page(w), {}, text, 30, 0)->addStretch();
    return w;
}

}  // namespace

QString tabName(Tab t) {
    switch (t) {
    case Tab::Subs: return tx("tab.subs");
    case Tab::Clean: return tx("tab.clean");
    case Tab::Decor: return tx("tab.decor");
    case Tab::Sound: return tx("tab.sound");
    default: return tx("tab.pro");
    }
}

QString tabHint(Tab t) {
    switch (t) {
    case Tab::Subs: return tx("hint.subs");
    case Tab::Clean: return tx("hint.clean");
    case Tab::Decor: return tx("hint.decor");
    case Tab::Sound: return tx("hint.sound");
    default: return tx("hint.pro");
    }
}

// Две кнопки в одну строку: в узкой панели поля кнопок меньше
static void pressable(Button *b) { b->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed); b->setMinimumWidth(b->sizeHint().width() - 12); }
RecordButton::RecordButton() : Button(Normal, tx("sound.record"), QStringLiteral("mic")) { setRecording(false, 0); }
void RecordButton::setRecording(bool on, double seconds) {
    const int s = int(seconds);
    setText(on ? tx("record.stop").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0')) : tx("sound.record"));
    setAccessibleName(text());
    setIconName(on ? QStringLiteral("stop") : QStringLiteral("mic"));
    setIconSize(on ? 10 : 15);
    setPadding(on ? 10 : 8, on ? 12 : 11);
    setGap(on ? 8 : 6);
    setFontSize(13, on ? 600 : 400);
    setIconColor(on ? QColor() : QColor(0xf2, 0x55, 0x5a));
    setKind(on ? Stop : Normal);
    pressable(this);
}
RecordButton *SidePanel::recordButton() const {
    for (QScrollArea *p : m_pages) if (p) for (QAbstractButton *b : p->findChildren<QAbstractButton *>()) if (auto *r = dynamic_cast<RecordButton *>(b)) return r;
    return nullptr;
}

QWidget *leftPage(Tab t) {
    QWidget *w;
    auto *v = page(w);
    auto *h = row(v, 6);
    switch (t) {
    case Tab::Subs: {
        auto *split = new QHBoxLayout;
        split->setSpacing(1);
        auto *a = new Button(Button::Primary, tx("subs.auto"));
        a->setCorners(true, false);
        a->setObjectName(QStringLiteral("auto"));
        auto *b = new Button(Button::Primary, {}, QStringLiteral("dn"));
        b->setObjectName(QStringLiteral("source"));
        b->setAccessibleName(tx("subs.source"));
        b->setToolTip(tx("subs.source"));
        b->setCorners(false, true);
        b->setIconSize(13);
        b->setFixedWidth(22);
        split->addWidget(a);
        split->addWidget(b);
        h->addLayout(split);
        auto *tr = new Button(Button::Normal, tx("subs.translate"));
        tr->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        tr->setMinimumWidth(tr->sizeHint().width() - 12);  // в узкой панели поля кнопки меньше
        tr->setObjectName(QStringLiteral("translate"));
        h->addWidget(tr);
        h->addStretch();
        auto *none = new QWidget;                 // пока реплик нет; список поставит окно
        none->setObjectName(QStringLiteral("empty"));
        auto *nv = new QVBoxLayout(none);
        nv->setContentsMargins(0, 0, 0, 0);
        v->addWidget(none, 1);
        auto *m = middle(nv, tx("subs.none"), tx("subs.none.text"), 14, 40);
        m->addSpacing(8);
        auto *q = new Label(tx("subs.have"), 13, 400, kGray);
        q->setAlignment(Qt::AlignCenter);
        m->addWidget(q);
        auto *load = new Button(Button::Normal, tx("subs.load"));
        load->setObjectName(QStringLiteral("load"));
        auto *own = new Button(Button::Normal, tx("subs.own"));     // первую реплику пишут сами: «+ Реплика» ещё не видна
        own->setObjectName(QStringLiteral("own"));
        own->setToolTip(tx("cue.add.tip"));
        auto *two = new QHBoxLayout;
        two->setSpacing(6);
        two->addStretch();
        two->addWidget(load);
        two->addWidget(own);
        two->addStretch();
        m->addLayout(two);
        m->addStretch();
        break;
    }
    case Tab::Clean: {
        auto *find = new Button(Button::Primary, tx("clean.burned"));
        find->setObjectName(QStringLiteral("burned"));
        find->setToolTip(tx("clean.burned.tip"));
        h->addWidget(find);
        h->addStretch();
        auto *k = row(v, 6);
        k->addWidget(new Label(tx("clean.new"), 13, 400, kGray), 1);
        const std::pair<const char *, QString> shapes[] = {{"rect", tx("clean.rect")}, {"oval", tx("clean.oval")}, {"poly", tx("clean.poly")}, {"obj", tx("clean.object")}};
        for (const auto &[icon, name] : shapes) {
            auto *b = new Button(Button::Tool, {}, QString::fromLatin1(icon));
            b->setObjectName(QString::fromLatin1(icon));
            b->setAccessibleName(name);
            b->setToolTip(name);
            b->setProperty("edits", true);
            b->setFill(QColor(0x2d, 0x2d, 0x2d));
            b->setFixedSize(32, 28);
            k->addWidget(b);
        }
        auto *list = new QWidget;                 // строки поставит CleanTab
        list->setObjectName(QStringLiteral("list"));
        board::addWide(v, list, 4);
        auto *none = new QWidget;
        none->setObjectName(QStringLiteral("empty"));
        auto *nv = new QVBoxLayout(none);
        nv->setContentsMargins(0, 0, 0, 0);
        middle(nv, tx("clean.none"), tx("clean.none.text"), 16, 30)->addStretch();
        v->addWidget(none, 1);
        break;
    }
    case Tab::Decor: {
        for (const auto &[kind, text, icon, name] : {std::tuple(Button::Primary, "decor.picture", "plus", "picture"), std::tuple(Button::Normal, "decor.drawing", "pen", "draw")}) {
            auto *b = new Button(kind, tx(text), QString::fromLatin1(icon));
            b->setObjectName(QString::fromLatin1(name));
            b->setIconSize(15);
            b->setPadding(8, 11);
            h->addWidget(b);
        }
        h->addStretch();
        auto *list = new QWidget;                 // картинок пока нет; строки поставит DecorTab
        list->setObjectName(QStringLiteral("list"));
        board::addWide(v, list, 4);
        auto *box = new QWidget;
        box->setObjectName(QStringLiteral("empty"));
        box->setFixedHeight(176);
        auto *bv = new QVBoxLayout(box);
        bv->setContentsMargins(0, 0, 0, 0);
        auto *m = middle(bv, tx("decor.none"), tx("decor.none.text"), 20, 0);
        m->setSpacing(6);
        m->addStretch();
        v->addWidget(box);
        auto *whole = new QWidget;
        whole->setObjectName(QStringLiteral("whole"));
        auto *wv = new QVBoxLayout(whole);
        wv->setContentsMargins(0, 0, 0, 0);
        wv->setSpacing(6);
        auto *title = new Label(tx("decor.whole"), 12, 400, kGray);
        title->setFixedHeight(24);
        auto *head = new QHBoxLayout;
        head->setContentsMargins(4, 0, 4, 0);
        head->addWidget(title);
        wv->addLayout(head);
        board::addWide(v, whole, 4);
        v->addStretch();
        break;
    }
    case Tab::Sound: {
        h->addWidget(new RecordButton);
        auto *music = new Button(Button::Normal, tx("sound.add.music"), QStringLiteral("plus"));
        music->setObjectName(QStringLiteral("music"));
        music->setIconSize(15);
        music->setPadding(8, 11);
        pressable(music);
        h->addWidget(music);
        h->addStretch();
        auto *none = new QWidget;                 // пока звука нет; дорожки поставит SoundTab
        none->setObjectName(QStringLiteral("empty"));
        auto *nv = new QVBoxLayout(none);
        nv->setContentsMargins(0, 0, 0, 0);
        middle(nv, tx("sound.none"), tx("sound.none.text"), 18, 40)->addStretch();
        v->addWidget(none, 1);
        break;
    }
    case Tab::Pro: {
        auto *l = new Label(tx("pro.frame"), 12, 400, kGray);
        l->setFixedHeight(24);
        h->addWidget(l);
        v->addStretch();
        break;
    }
    }
    return w;
}

QWidget *rightPage(Tab t) {
    switch (t) {
    case Tab::Clean:
    case Tab::Decor: {
        QWidget *w;
        auto *hint = hintOnly(tx(t == Tab::Clean ? "clean.right" : "decor.right"));
        hint->setObjectName(QStringLiteral("hint"));
        page(w)->addWidget(hint, 1);
        return w;
    }
    case Tab::Sound: return hintOnly(tx("sound.right"));
    case Tab::Pro: return hintOnly(tx("pro.right"));
    default: break;
    }
    QWidget *w;
    auto *v = page(w);
    v->addStretch();
    auto *all = new Button(Button::Link, tx("look.all"));
    all->setObjectName(QStringLiteral("all"));
    v->addWidget(all, 0, Qt::AlignLeft);
    return w;
}

SidePanel::SidePanel(bool left, QWidget *parent) : QWidget(parent) {
    for (int i = 0; i < kTabs; ++i) {
        auto *s = new QScrollArea(this);
        s->setFrameShape(QFrame::NoFrame);
        s->setWidgetResizable(true);
        s->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        s->setFocusPolicy(Qt::NoFocus);
        s->setWidget(left ? leftPage(Tab(i)) : rightPage(Tab(i)));
        s->setVisible(i == 0);
        m_pages[i] = s;
    }
    if (!left) m_all = dynamic_cast<Button *>(page(Tab::Subs)->findChild<QAbstractButton *>(QStringLiteral("all")));
}

QWidget *SidePanel::page(Tab t) const { return m_pages[int(t)]->widget(); }

void SidePanel::setTab(Tab t) {
    if (t == m_tab) return;
    m_pages[int(t)]->setGeometry(rect());
    m_pages[int(t)]->show();
    m_pages[int(m_tab)]->hide();
    m_tab = t;
}

void SidePanel::resizeEvent(QResizeEvent *) {
    // Места мало — строки ближе друг к другу, как на листе «Самое маленькое окно»
    // Панель 240 (окно уже 1200, крупный масштаб Windows) — поля и названия уже
    const int side = width() < 280 ? 8 : 12;
    for (QScrollArea *s : m_pages) {
        s->widget()->layout()->setSpacing(height() < 400 ? 4 : 6);
        s->widget()->layout()->setContentsMargins(side, 10, side, 10);
        for (QWidget *l : s->widget()->findChildren<QWidget *>(QStringLiteral("name"))) l->setFixedWidth(side == 8 ? 72 : 80);
        s->setGeometry(rect());
    }
}

void SidePanel::paintEvent(QPaintEvent *) { QPainter(this).fillRect(rect(), QColor(kPanel)); }
