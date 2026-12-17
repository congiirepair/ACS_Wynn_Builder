#pragma once
#include <QSyntaxHighlighter>
#include <QRegularExpression>

class ArubaHighlighter : public QSyntaxHighlighter {
    Q_OBJECT
public:
    ArubaHighlighter(QTextDocument *parent = nullptr);

protected:
    void highlightBlock(const QString &text) override;

private:
    QTextCharFormat keywordFormat;
    QTextCharFormat stringFormat;
    QTextCharFormat commentFormat;
};
