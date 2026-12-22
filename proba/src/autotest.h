#pragma once
#include "window.h"
#include <QString>
// Возвращает 0, если все проверки прошли. Итог и скриншоты кладёт в папку out.
int runAutotest(Engine &engine, MainWindow &w, const QString &out, bool brief);
