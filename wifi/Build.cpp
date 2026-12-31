#include "Lab.h"
#include "Graph.h"
namespace Wifi {
void Lab::build()
{
    auto plain = [](const QString &t) { auto *l = new QLabel(t); l->setTextFormat(Qt::PlainText); return l; };
    auto btn = [](const QString &t) { auto *b = new QPushButton(t); b->setAutoDefault(false); return b; };
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 10); root->setSpacing(6);
    auto *head = new QHBoxLayout;
    auto *title = plain("WiFi analyzer"); title->setObjectName("title");
    sample = btn("Sample data"); sample->setToolTip("Practice with fictional radios. Scan now returns to the adapter."); load = btn("Open"); save = btn("Save"); save->setToolTip("Save all rows as a local JSON survey");
    compare = btn("Compare"); compare->setToolTip("Open an older survey as Before. Current rows are After."); csv = btn("Export CSV"); csv->setToolTip("Export visible rows only");
    head->addWidget(title); head->addStretch();
    head->addWidget(sample); head->addWidget(load); head->addWidget(save);
    head->addWidget(compare); head->addWidget(csv); root->addLayout(head);
    auto *bar = new QHBoxLayout;
#ifdef ACS_FORM_CHECKS
    QStringList names{"Sample adapter"};
#else
    QStringList names = qApp->arguments().contains("--wifi-test") ? QStringList{"Sample adapter"} : adapters();
#endif
    if (names.isEmpty()) names << "No WiFi adapter";
    adapter = new QComboBox; adapter->addItems(names); adapter->setMinimumContentsLength(10); adapter->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); adapter->setMaximumWidth(265);
    scan = btn("Scan now"); scan->setObjectName("primary");
    autoScan = new QCheckBox("Live off"); autoScan->setToolTip("Refresh every 15 s (1.5 s for samples)");
    query = new QLineEdit; query->setPlaceholderText("Filter SSID, BSSID or channel"); query->setClearButtonEnabled(true);
    band = new QComboBox; band->addItems({"All bands", "2.4", "5", "6"});
    security = new QComboBox; security->addItems({"All security", "Open", "Protected"});
    bar->addWidget(adapter); bar->addWidget(scan); bar->addWidget(autoScan); bar->addStretch();
    bar->addWidget(query); bar->addWidget(band); bar->addWidget(security); bar->setStretchFactor(query, 1); root->addLayout(bar);
    status = plain("Ready  ·  Choose Scan now for this adapter or Sample data to explore."); status->setObjectName("status"); status->setWordWrap(true);
    summary = plain(""); summary->setObjectName("summary"); summary->setWordWrap(true);
    root->addWidget(status); root->addWidget(summary);
    tabs = new QTabWidget;
    auto *netPage = new QWidget; auto *netBox = new QVBoxLayout(netPage);
    net = new QTableWidget; net->setToolTip("Double-click a network for AP details"); plot = makePlot(this, false);
    netBox->setContentsMargins(5, 5, 5, 5);
    auto *netSplit = new QSplitter(Qt::Horizontal);
    net->setMinimumWidth(385);
    netSplit->addWidget(net);
    mini = makePlot(this, true);
    mini->setMinimumWidth(330);
    netSplit->addWidget(mini);
    netSplit->setChildrenCollapsible(false);
    netSplit->setSizes({680, 500});
    netBox->addWidget(netSplit);
    channels = new QTableWidget; channels->setToolTip("Overlap counts other visible BSSIDs on different primary channels with known overlapping widths. Load is reported by the AP."); trend = makePlot(this, true);
    advice = new QListWidget; advice->setWordWrap(true); advice->setAlternatingRowColors(true); diff = new QTableWidget;
    tabs->addTab(netPage, "Networks"); tabs->addTab(channels, "Channels");
    tabs->addTab(trend, "Signal history"); tabs->addTab(advice, "Health"); tabs->addTab(diff, "Compare");
    auto *split = new QSplitter(Qt::Vertical);
    split->addWidget(tabs);
    split->addWidget(plot);
    split->setChildrenCollapsible(false);
    split->setSizes({300, 260});
    root->addWidget(split, 1);
    detail = plain("Select a radio to follow its signal."); detail->setObjectName("detail"); detail->setWordWrap(true);
    root->addWidget(detail);
    graphWire(this);
}
} // namespace Wifi
