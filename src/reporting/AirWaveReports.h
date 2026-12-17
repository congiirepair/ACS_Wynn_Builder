#pragma once
#include <QUrl>

class QWidget;

namespace AirWave {
inline constexpr char stationsHost[] = "airwave.coxhn.net";

inline bool allowed(const QUrl &url) {
    return url.isValid() && url.scheme() == "https" && url.host() == stationsHost && url.port(443) == 443 &&
           url.userInfo().isEmpty();
}

void chooseController(QWidget *parent);
}
