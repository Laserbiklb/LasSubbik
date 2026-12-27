#pragma once
#include <QString>
// «Сведения о компьютере» построчно. Имён и папок здесь нет. Может занять до секунды — звать не из окна.
QString computerText(const QString &display, const QString &data);
// Собственная память лучшей видеокарты, байт; узнаётся один раз
quint64 videoMemory(bool nvidia = false);           // nvidia — только среди карт NVIDIA
