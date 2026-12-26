#include "options.h"

const std::vector<Option> &options() {
    static const std::vector<Option> all = {
        {"saveSilently", false}, {"undoSteps", 1000, false}, {"timeInFrames", false}, {"pro", false}, {"maskBrush", 20, false}, {"playStay", false}, {"touchpad", false}, {"magnet", true, false}, {"closeGaps", true}, {"paceTogether", true}, {"toStart", true}, {"motion", true}, {"showOriginal", true}, {"volume", 100, false}, {"quality", QStringLiteral("auto")}, {"messageSpot", QStringLiteral("br")},
        {"windowsNotify", true}, {"serviceLimit", 50, false}, {"updateAuto", true}, {"fitLoud", false}, {"asrWhere", QStringLiteral("here")}, {"asrWords", false}, {"asrWho", false}, {"translateWay", QStringLiteral("chatgpt")}};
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
