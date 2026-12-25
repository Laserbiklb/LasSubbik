#include "offwindow.h"
#include <QApplication>
#include <QKeyEvent>
#include <windows.h>

OffWindow::OffWindow(const QString &title, int seconds) : Dialog(nullptr, title, 440), m_left(seconds) {
    m_text = new Label(tx("off.text").arg(m_left), 13, 400, 0xffd2d2d2, this);
    m_text->setWrap(1.5);
    m_stay = new Button(Button::Primary, tx("off.stay"), {}, this);
    m_stay->setFontSize(13, 600);
    const QRect b = body();
    int y = b.top() + kHeader + 4;
    m_text->setGeometry(b.left() + 20, y, b.width() - 40, m_text->heightForWidth(b.width() - 40));
    y += m_text->height() + 18;
    const int w = m_stay->sizeHint().width();
    m_stay->setGeometry(b.right() + 1 - 20 - w, y, w, 28);
    setBodyHeight(y + 28 + 18 - b.top());
    connect(m_stay, &QAbstractButton::clicked, this, [this] { close(); });
    connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });
}

void OffWindow::ask() {
    // Вопрос в программе это окно не запирает: оно открылось позже
    setWindowModality(Qt::ApplicationModal);
    openAt({}, false, false);
    m_timer.start(1000);
}

void OffWindow::tick() {
    if (--m_left <= 0) {
        m_over = true;
        m_timer.stop();
        const auto run = onTime;
        close();
        if (run) run();
        return;
    }
    m_text->setText(tx("off.text").arg(m_left));
    // Обычные окна Dialog держатся сверху три секунды, это — до конца
    SetWindowPos(HWND(winId()), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void OffWindow::closeEvent(QCloseEvent *e) {
    m_timer.stop();
    if (!std::exchange(m_over, true) && onStay) onStay();
    Dialog::closeEvent(e);
}

void OffWindow::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) close();
    else Dialog::keyPressEvent(e);
}

bool turnOffComputer() {
    HANDLE t = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &t)) return false;
    TOKEN_PRIVILEGES p{1, {{{}, SE_PRIVILEGE_ENABLED}}};
    const bool may = LookupPrivilegeValueW(nullptr, L"SeShutdownPrivilege", &p.Privileges[0].Luid) && AdjustTokenPrivileges(t, FALSE, &p, 0, nullptr, nullptr) && GetLastError() == ERROR_SUCCESS;
    CloseHandle(t);
    return may && ExitWindowsEx(EWX_POWEROFF, SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_FLAG_PLANNED);
}
