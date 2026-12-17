#include <QtWidgets>
#include "ui/ArubaHighlighter.h"

ArubaHighlighter::ArubaHighlighter(QTextDocument *parent) : QSyntaxHighlighter(parent) {
    keywordFormat.setForeground(QColor("#acdfff"));
    keywordFormat.setFontWeight(QFont::Bold);
    stringFormat.setForeground(QColor("#aedbc7"));
    commentFormat.setForeground(QColor("#bcbec4"));
}

void ArubaHighlighter::highlightBlock(const QString &text) {
    if (document()->property("preview").toBool()) {
        const int tab = text.indexOf('\t');
        if (tab > 0) {
            setFormat(0, tab, commentFormat);
            if (text.startsWith("SSID\t"))
                setFormat(tab + 1, text.size() - tab - 1, keywordFormat);
        } else if (text.startsWith("AP groups")) {
            QTextCharFormat heading;
            heading.setFontWeight(QFont::DemiBold);
            setFormat(0, text.size(), heading);
        }
        return;
    }
    if (text.startsWith("! ERROR:")) {
        setFormat(0, text.size(), QColor("#ffb6ae"));
        return;
    }
    QRegularExpression stringRegex("\".*?\"");
    QRegularExpressionMatchIterator i = stringRegex.globalMatch(text);
    while (i.hasNext()) {
        QRegularExpressionMatch match = i.next();
        setFormat(match.capturedStart(), match.capturedLength(), stringFormat);
    }

    static const QStringList keywords = {"aaa",
                                         "authentication",
                                         "profile",
                                         "wlan",
                                         "ssid-profile",
                                         "virtual-ap",
                                         "ap-group",
                                         "vlan",
                                         "opmode",
                                         "configuration",
                                         "write",
                                         "memory",
                                         "change-config-node",
                                         "configure",
                                         "terminal",
                                         "no",
                                         "end"};
    for (const QString &kw : keywords) {
        QRegularExpression kwRegex("\\b" + kw + "\\b");
        QRegularExpressionMatchIterator j = kwRegex.globalMatch(text);
        while (j.hasNext()) {
            QRegularExpressionMatch match = j.next();
            setFormat(match.capturedStart(), match.capturedLength(), keywordFormat);
        }
    }

    if (text.startsWith("!")) {
        setFormat(0, text.length(), commentFormat);
    }
}
