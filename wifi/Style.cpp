#include "Lab.h"
namespace Wifi {
QString style()
{
    return QStringLiteral(R"QSS(
QDialog#lab{background:#101923;color:#f4f7fb;}
QDialog#lab QLabel{background:transparent;color:#f4f7fb;}
QDialog#lab QTableView,QDialog#lab QTreeView,QDialog#lab QListView,QDialog#lab QListWidget{background:#152230;alternate-background-color:#182938;color:#f4f7fb;gridline-color:#2a3f52;border:1px solid #2a3f52;border-radius:8px;selection-background-color:#1e7f74;selection-color:#fff;outline:0;}
QDialog#lab QTableView::item,QDialog#lab QTreeView::item,QDialog#lab QListView::item,QDialog#lab QListWidget::item{padding:4px 5px;border-radius:5px;}
QDialog#lab QHeaderView::section{background:#182938;color:#cfe0ec;padding:6px 8px;border:0;border-bottom:1px solid #2a3f52;font-weight:600;}
QDialog#lab QPushButton,QDialog#lab QComboBox,QDialog#lab QLineEdit,QDialog#lab QSpinBox{background:#182938;color:#f4f7fb;border:1px solid #2a3f52;border-radius:8px;padding:7px 12px;selection-background-color:#1e7f74;selection-color:#fff;}
QDialog#lab QPushButton:hover,QDialog#lab QComboBox:hover,QDialog#lab QLineEdit:hover,QDialog#lab QSpinBox:hover{background:#1d3042;border-color:#3b5b70;}
QDialog#lab QPushButton:pressed{background:#14212d;}
QDialog#lab QPushButton:disabled{color:#6f8394;background:#14212d;border-color:#243646;}
QDialog#lab QPushButton#primary{background:#54e3bc;color:#08231d;border-color:#54e3bc;font-weight:700;padding:8px 16px;}
QDialog#lab QPushButton#primary:hover{background:#72efcb;border-color:#72efcb;}
QDialog#lab QPushButton#primary:pressed{background:#3fcba6;border-color:#3fcba6;}
QDialog#lab QLabel#title{font-size:17px;font-weight:700;color:#fff;}
QDialog#lab QLabel#summary{background:#152230;border:1px solid #2a3f52;border-radius:10px;padding:5px 10px;color:#eaf2f8;}
QDialog#lab QLabel#status{color:#54e3bc;font-weight:600;}
QDialog#lab QLabel#detail{color:#a9bdce;}
QDialog#lab QTabWidget::pane{background:#152230;border:1px solid #2a3f52;border-radius:8px;}
QDialog#lab QTabBar::tab{background:#152230;color:#b9cad8;padding:6px 10px;margin-right:2px;border:1px solid #2a3f52;border-bottom:0;border-top-left-radius:8px;border-top-right-radius:8px;}
QDialog#lab QTabBar::tab:hover{background:#182938;color:#fff;}
QDialog#lab QTabBar::tab:selected{background:#1e7f74;color:#fff;border-color:#2aa99b;}
QDialog#lab QComboBox QAbstractItemView{background:#152230;color:#f4f7fb;border:1px solid #2a3f52;selection-background-color:#1e7f74;selection-color:#fff;outline:0;}
QDialog#lab QMenu{background:#152230;color:#f4f7fb;border:1px solid #2a3f52;border-radius:8px;padding:4px;}
QDialog#lab QMenu::item{padding:6px 12px;border-radius:5px;} QDialog#lab QMenu::item:selected{background:#1e7f74;color:#fff;}
QDialog#lab QCheckBox{background:transparent;color:#f4f7fb;}
QDialog#lab QScrollBar:vertical,QDialog#lab QScrollBar:horizontal{background:#152230;border:0;}
QDialog#lab QScrollBar::handle:vertical,QDialog#lab QScrollBar::handle:horizontal{background:#3b5b70;border-radius:4px;min-height:24px;min-width:24px;}
QDialog#lab QCheckBox::indicator{width:14px;height:14px;border-radius:4px;border:2px solid #90abbf;background:#162534;}
QDialog#lab QCheckBox::indicator:checked{background:#54e3bc;border:2px solid #218476;}
QDialog#lab QCheckBox:checked{color:#54e3bc;font-weight:700;}
QDialog#lab QListWidget::item{padding:8px 10px;border-bottom:1px solid #23374a;}
QDialog#lab QScrollBar::add-line,QDialog#lab QScrollBar::sub-line{width:0px;height:0px;}
QDialog#lab QSplitter::handle{background:#263b50;width:4px;height:4px;}
QDialog#lab QSplitter::handle:hover{background:#4a85a6;}
QDialog#lab QPushButton#copyBands,QDialog#lab QPushButton#expandGraphs { padding:4px 10px; border-radius:6px; color:#c9e6ff; background:#14314a; border:1px solid #2d5473; }
QDialog#lab QPushButton#copyBands:hover,QDialog#lab QPushButton#expandGraphs:hover { background:#214467; }
QDialog#lab QHeaderView::section {padding:5px 6px;}
)QSS");
}
}