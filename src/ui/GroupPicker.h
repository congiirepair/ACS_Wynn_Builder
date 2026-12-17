#pragma once
#include "controllers/Sites.h"
#include <QStringList>
class QWidget;
class QTreeWidget;

QTreeWidget *apGroupPicker(QWidget *parent);
void addTreeCategory(QTreeWidget *tree, const QString &title, const QStringList &items);
void populateArubaTree(QTreeWidget *tree, int siteIndex, const ApGroupData &apData);
