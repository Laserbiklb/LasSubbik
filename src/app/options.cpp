#include "options.h"
#include "computer.h"

const std::vector<Option> &options() {
    static const std::vector<Option> all = {
        {"saveSilently", false}, {"autosave", QStringLiteral("now")}, {"undoSteps", 1000, false}, {"timeInFrames", false}, {"maskBrush", 20, false}, {"playStay", false}, {"touchpad", false}, {"magnet", true, false}, {"closeGaps", true}, {"paceTogether", true}, {"toStart", true}, {"motion", true}, {"showOriginal", true}, {"volume", 100, false}, {"quality", QStringLiteral("auto")}, {"messageSpot", QStringLiteral("br")},
        {"windowsNotify", true}, {"serviceLimit", 50, false}, {"updateAuto", true}, {"guideFirst", true}, {"fitLoud", false}, {"asrWhere", QStringLiteral("here")}, {"asrWords", false}, {"asrWho", false}, {"trackWay", QStringLiteral("object")}, {"translateWay", QStringLiteral("chatgpt")}, {"offlineModel", QString()}};
    return all;
}

QJsonValue option(const Settings &s, const char *key) {
    for (const Option &o : options()) {
        if (qstrcmp(o.key, key)) continue;
        const QJsonValue v = s.value(QLatin1String(key));
        return v.type() == o.usual.type() ? v : o.usual;
    }
    Q_ASSERT(false);
    return {};
}

int offlineBest() { return videoMemory() >= 7600ull << 20 ? 1 : 0; }
int offlineModel(const Settings &s) {
    const QString id = option(s, "offlineModel").toString();
    for (int i = 0; i < 3; ++i) if (id == QLatin1String(kOffline[i])) return i;
    return offlineBest();
}
