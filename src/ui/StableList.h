#pragma once

#include <QListWidget>
#include <QSignalBlocker>
#include <QList>
#include <QSet>

namespace ec {
// Reconcile rows by stable ID. A route/HELLO refresh must not clear the model,
// recreate unchanged items, or emit a conversation-selection signal.
struct StableListRow {
    QString id;
    QString text;
    QString tooltip;
    QVariant extra;
    bool enabled = true;
};

inline QString selectedListId(const QListWidget *list) {
    const auto *item = list->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString{};
}

inline void reconcileList(QListWidget *list, const QList<StableListRow> &rows,
                          const QString &selectedId) {
    const QSignalBlocker blocker(list);
    QSet<QString> desired;
    for (const auto &row : rows) desired.insert(row.id);
    for (int i = list->count() - 1; i >= 0; --i)
        if (!desired.contains(list->item(i)->data(Qt::UserRole).toString()))
            delete list->takeItem(i);

    QListWidgetItem *selected = nullptr;
    for (int i = 0; i < rows.size(); ++i) {
        const auto &row = rows[i];
        QListWidgetItem *item = nullptr;
        for (int j = i; j < list->count(); ++j) {
            if (list->item(j)->data(Qt::UserRole).toString() != row.id) continue;
            item = list->item(j);
            if (j != i) { list->takeItem(j); list->insertItem(i, item); }
            break;
        }
        if (!item) {
            item = new QListWidgetItem;
            item->setData(Qt::UserRole, row.id);
            list->insertItem(i, item);
        }
        if (item->text() != row.text) item->setText(row.text);
        if (item->toolTip() != row.tooltip) item->setToolTip(row.tooltip);
        if (item->data(Qt::UserRole + 1) != row.extra) item->setData(Qt::UserRole + 1, row.extra);
        const auto flags = row.enabled ? Qt::ItemFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled)
                                       : Qt::ItemFlags(Qt::NoItemFlags);
        if (item->flags() != flags) item->setFlags(flags);
        if (!selectedId.isEmpty() && row.id == selectedId) selected = item;
    }
    if (list->currentItem() != selected) list->setCurrentItem(selected);
}
} // namespace ec
