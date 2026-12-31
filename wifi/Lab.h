#pragma once

#include <QtWidgets>
#include <QtConcurrent>
#include "Model.h"

namespace Wifi {

void showLab(QWidget *parent);
int selfTest(QApplication &app);

class Lab final : public QDialog {
public:
    explicit Lab(QWidget *parent);

    QLineEdit *query = nullptr;
    QComboBox *band = nullptr;
    QComboBox *adapter = nullptr;
    QComboBox *security = nullptr;
    QCheckBox *autoScan = nullptr;
    QPushButton *scan = nullptr;
    QPushButton *sample = nullptr;
    QPushButton *save = nullptr;
    QPushButton *load = nullptr;
    QPushButton *csv = nullptr;
    QPushButton *compare = nullptr;
    QLabel *status = nullptr;
    QLabel *summary = nullptr;
    QLabel *detail = nullptr;
    QTabWidget *tabs = nullptr;
    QTableWidget *net = nullptr;
    QTableWidget *channels = nullptr;
    QTableWidget *diff = nullptr;
    QListWidget *advice = nullptr;
    QWidget *plot = nullptr;
    QWidget *mini = nullptr;
    QString focusKey;
    QWidget *trend = nullptr;
    QTimer timer;
    QFutureWatcher<Reading> watcher;
    Reading data;
    Reading baseline;
    QList<Radio> filtered;
    QString selected;
    QMap<QString, QList<QPair<qint64, int>>> history;
    bool demoMode = false;
    int frame = 0;

    void build();
    void wire();
    void startScan();
    void ingest(Reading next);
    void refresh();
    void fillNetworks();
    void fillChannels();
    void fillDiff();
    void focusRadio();
    void fileActions();
};

QWidget *makePlot(Lab *lab, bool trend);
QString style();
void tableSetup(QTableWidget *table, QStringList columns);
void cell(QTableWidget *table, int row, int column, QVariant value);

} // namespace Wifi
