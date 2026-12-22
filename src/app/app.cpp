#include "app.h"
#include "popup.h"
#include "theme.h"

bool prepareApp(QApplication &app, QTranslator &tr) {
    const bool ok = tr.load(QStringLiteral(":/i18n/lassubbik_ru.qm"));
    app.installTranslator(&tr);
    theme::apply();
    new Tooltips(&app);
    return ok;
}
