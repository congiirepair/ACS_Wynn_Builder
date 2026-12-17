#pragma once
#include <QPainter>
#include <QPlainTextEdit>
#include <QTextBlock>

// Draw rules in the preview's blank lines without adding characters to copied
// text, changing the script document, or overlaying the deployment console.
class WorkspaceOutput final : public QPlainTextEdit {
public:
    using QPlainTextEdit::QPlainTextEdit;

protected:
    void paintEvent(QPaintEvent *event) override {
        QPlainTextEdit::paintEvent(event);
        if (!document()->property("preview").toBool())
            return;
        QPainter painter(viewport());
        painter.setPen(QColor("#303237"));
        for (auto line = firstVisibleBlock(); line.isValid(); line = line.next()) {
            const auto rect = blockBoundingGeometry(line).translated(contentOffset());
            if (rect.top() > viewport()->height())
                break;
            if (line.length() == 1 && line.previous().text().contains('\t')) {
                const int y = qRound(rect.center().y());
                painter.drawLine(0, y, viewport()->width(), y);
            }
        }
    }
};
