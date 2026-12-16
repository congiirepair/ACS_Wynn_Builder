#pragma once
#include <QtWidgets>
#include <QJsonObject>
#include <QJsonArray>

namespace AirWave {
// Session-only index. Keep the link with its own row, never look up a title
// again after filtering. Report metadata is displayed as plain text.
class ReportCatalog final : public QWidget {
    QLineEdit *search;
    QLabel *count;
    QTableWidget *table;
    QSet<QString> links;
    QStringList index;
    int total=0;
    bool loading=false;
    int checkedCount=0;

    void updateDelete() {
        remove->setText(checkedCount ? QString("Delete selected (%1)").arg(checkedCount) : "Delete selected");
        remove->setEnabled(!loading && checkedCount>0);
    }

    void filter() {
        const auto terms=search->text().simplified().split(' ',Qt::SkipEmptyParts);
        int matches=0;
        for (int row=0;row<index.size();++row) {
            bool visible=true;
            for (const auto &term:terms)
                if (!index[row].contains(term,Qt::CaseInsensitive)) { visible=false; break; }
            table->setRowHidden(row,!visible);
            auto *item=table->item(row,0);
            if (!visible && item && item->checkState()==Qt::Checked) item->setCheckState(Qt::Unchecked);
            if (visible) ++matches;
        }
        const int available=qMax(total,table->rowCount());
        count->setText(matches==available ? QString("%1 reports").arg(matches) :
            QString("%1 of %2 reports").arg(matches).arg(available));
        open->setEnabled(!selected().isEmpty());
    }
public:
    QPushButton *refresh,*open,*remove;
    explicit ReportCatalog(QWidget *parent):QWidget(parent) {
        setObjectName("generatedReports");
        auto *layout=new QVBoxLayout(this);
        layout->setContentsMargins(18,12,18,16);
        layout->setSpacing(12);
        auto *head=new QHBoxLayout;
        auto *title=new QLabel("Generated reports");
        title->setObjectName("panelTitle");
        head->addWidget(title);
        head->addStretch();
        count=new QLabel;
        head->addWidget(count);
        refresh=new QPushButton("Refresh");
        refresh->setObjectName("refreshReports");
        refresh->setAutoDefault(false);
        head->addWidget(refresh);
        layout->addLayout(head);
        search=new QLineEdit;
        search->setObjectName("searchReports");
        search->setPlaceholderText("Search titles, SSIDs, users, dates or report IDs");
        search->setClearButtonEnabled(true);
        layout->addWidget(search);
        table=new QTableWidget(0,8);
        table->setObjectName("generatedTable");
        table->setHorizontalHeaderLabels({"Title","Generated","User","Subject","Start","End","ID","Type"});
        table->verticalHeader()->hide();
        table->verticalHeader()->setDefaultSectionSize(33);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        table->setWordWrap(false);
        table->setShowGrid(false);
        table->setAlternatingRowColors(true);
        table->setStyleSheet("QTableWidget{background:#101929;alternate-background-color:#142035;"
            "color:#eaf2ff;border:1px solid #34455e;selection-background-color:#21578e;"
            "selection-color:white;} QHeaderView::section{background:#1d2c42;color:#d9e7fa;"
            "padding:7px;border:0;border-bottom:1px solid #405572;}");
        const int widths[]={188,169,88,140,158,158,73,100};
        for (int i=0;i<table->columnCount();++i) table->setColumnWidth(i,widths[i]);
        layout->addWidget(table,1);
        open=new QPushButton("Open PDF");
        open->setAutoDefault(false);
        open->setObjectName("openGeneratedPdf");
        open->setEnabled(false);
        auto *actions=new QHBoxLayout;
        layout->addLayout(actions);
        remove=new QPushButton;
        remove->setObjectName("deleteReports");
        remove->setAutoDefault(false);
        remove->setStyleSheet("QPushButton:enabled { color: #ffb6ae; }");
        updateDelete();
        actions->addWidget(remove);
        actions->addStretch();
        actions->addWidget(open);
        connect(table,&QTableWidget::itemChanged,this,[this](QTableWidgetItem *item){
            if (loading || item->column()!=0) return;
            checkedCount+=item->checkState()==Qt::Checked ? 1 : -1;
            updateDelete();
        });
        connect(search,&QLineEdit::textChanged,this,[this]{ filter(); });
        connect(table,&QTableWidget::itemSelectionChanged,this,[this]{open->setEnabled(!selected().isEmpty());});
        connect(table,&QTableWidget::cellActivated,this,[this](int row,int){
            if (row==table->currentRow()) open->click();
        });
    }
    QJsonArray checked() const {
        QJsonArray items;
        QHash<QString,int> titles;
        for (int r=0;r<table->rowCount();++r) ++titles[table->item(r,0)->text()];
        if (!loading) for (int row=0;row<table->rowCount();++row) {
            auto *cell=table->item(row,0);
            if (cell && !table->isRowHidden(row) && cell->checkState()==Qt::Checked &&
                cell->flags().testFlag(Qt::ItemIsUserCheckable)) {
                auto run=cell->data(Qt::UserRole).toJsonObject();
                run["uniqueTitle"]=titles.value(cell->text())==1;
                items.append(run);
            }
        }
        return items;
    }
    bool confirmRemoval(const QJsonArray &items) {
        QDialog review(this);
        review.setObjectName("reviewReportRemoval");
        review.setWindowTitle("Delete generated reports");
        auto *body=new QVBoxLayout(&review);
        auto *warning=new QLabel(QString("Permanently delete %1 from AirWave for everyone?\nSaved report definitions will stay in place.")
            .arg(items.size()==1 ? QString("this generated report") : QString("these %1 generated reports").arg(items.size())));
        body->addWidget(warning);
        auto *runs=new QListWidget;
        runs->setWordWrap(true);
        for (const auto &row:items) {
            const auto item=row.toObject();
            runs->addItem(QStringList{item["title"].toString(),item["time"].toString(),item["owner"].toString(),
                "ID "+item["id"].toString()}.join("  ·  ")+"\n"+item["from"].toString()+" – "+item["to"].toString());
        }
        body->addWidget(runs);
        auto *buttons=new QDialogButtonBox(QDialogButtonBox::Cancel);
        auto *confirm=buttons->addButton("Delete from AirWave",QDialogButtonBox::DestructiveRole);
        confirm->setObjectName("confirmDeleteReports");
        confirm->setAutoDefault(false);
        buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
        connect(confirm,&QPushButton::clicked,&review,&QDialog::accept);
        connect(buttons,&QDialogButtonBox::rejected,&review,&QDialog::reject);
        body->addWidget(buttons);
        review.resize(620,320);
        return review.exec()==QDialog::Accepted;
    }
    QJsonObject selected() const {
        const int row=table->currentRow();
        if (loading || row<0 || table->isRowHidden(row) || !table->item(row,0) ||
            !table->item(row,0)->isSelected()) return {};
        return table->item(row,0)->data(Qt::UserRole).toJsonObject();
    }
    void searchTitle(const QString &title) {
        search->setText(title);
        search->selectAll();
    }
    bool containsId(const QString &id) const {
        for (int r=0;r<table->rowCount();++r) if (table->item(r,6)->text()==id) return true;
        return false;
    }
    void clearRows(bool newSession=false) {
        loading=true;
        checkedCount=0;
        updateDelete();
        if (newSession) search->clear();
        refresh->setEnabled(false);
        table->setRowCount(0);
        links.clear();
        index.clear();
        total=0;
        filter();
    }
    void append(const QJsonArray &rows,int available) {
        total=available;
        table->setUpdatesEnabled(false);
        for (const auto &entry:rows) {
            const auto item=entry.toObject();
            const auto href=item["href"].toString();
            if (!href.isEmpty() && links.contains(href)) continue;
            if (!href.isEmpty()) links.insert(href);
            const bool pending=item["pending"].toBool();
            const int row=table->rowCount();
            const QStringList values={item["title"].toString(),item["time"].toString(),
                item["owner"].toString(),item["subject"].toString(),item["from"].toString(),
                item["to"].toString(),item["id"].toString(),item["type"].toString()};
            index.append(values.join(" "));
            table->insertRow(row);
            for (int i=0;i<values.size();++i) {
                auto *cell=new QTableWidgetItem(values[i]);
                if (i==0 && !href.isEmpty() && !pending) cell->setData(Qt::UserRole,item);
                cell->setToolTip(values[i].toHtmlEscaped());
                if (href.isEmpty()) {
                    cell->setFlags(cell->flags() & ~Qt::ItemIsSelectable);
                    cell->setForeground(QColor(pending && i==1 ? "#ffd184" : "#9aaec5"));
                }
                table->setItem(row,i,cell);
            }
        }
        filter();
        table->setUpdatesEnabled(true);
    }
    bool finish(bool complete) {
        const bool all=complete && table->rowCount()>=total;
        if (all) {
            QHash<QString,int> ids;
            for (int row=0;row<table->rowCount();++row) ++ids[table->item(row,6)->text()];
            for (int row=0;row<table->rowCount();++row) {
                auto *cell=table->item(row,0);
                const auto item=cell->data(Qt::UserRole).toJsonObject();
                if (item["deletable"].toBool() && ids.value(item["id"].toString())==1)
                    cell->setCheckState(Qt::Unchecked);
            }
        }
        loading=false;
        refresh->setEnabled(true);
        filter();
        search->setFocus();
        return all;
    }
};
}
