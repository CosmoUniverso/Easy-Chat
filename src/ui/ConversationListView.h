#pragma once
#include <QListWidget>
#include <QSignalBlocker>
#include <QScrollBar>

namespace ec {
struct ConversationRow {
    QString id, text, tooltip;
    int unread = 0;
};
// Retain item identity and avoid repaint/model churn for unchanged rows.
inline void reconcileConversationRows(QListWidget *list, const QList<ConversationRow> &rows,
                                      const QString &selected) {
    const QSignalBlocker blocker(list);
    const int scroll = list->verticalScrollBar()->value();
    for (int i = 0; i < rows.size(); ++i) {
        const auto &row = rows[i];
        QListWidgetItem *item = i < list->count() ? list->item(i) : nullptr;
        if (!item || item->data(Qt::UserRole).toString() != row.id) {
            int existing = i + 1;
            while (existing < list->count() && list->item(existing)->data(Qt::UserRole).toString() != row.id)
                ++existing;
            item = existing < list->count() ? list->takeItem(existing) : new QListWidgetItem;
            item->setData(Qt::UserRole, row.id);
            list->insertItem(i, item);
        }
        if (item->text() != row.text) item->setText(row.text);
        if (item->toolTip() != row.tooltip) item->setToolTip(row.tooltip);
        const QVariant unread = row.unread > 0 ? QVariant(row.unread) : QVariant();
        if (item->data(Qt::UserRole + 1) != unread) item->setData(Qt::UserRole + 1, unread);
    }
    while (list->count() > rows.size()) delete list->takeItem(list->count()-1);
    int selectedRow = -1;
    for (int i = 0; i < rows.size(); ++i) if (rows[i].id == selected) { selectedRow = i; break; }
    if (list->currentRow() != selectedRow) list->setCurrentRow(selectedRow);
    list->verticalScrollBar()->setValue(scroll);
}
}
