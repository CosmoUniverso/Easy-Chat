#include "app/Appearance.h"
#include <QApplication>
#include <QColor>
#include <QPalette>
#include <QStyleFactory>
#include <QFile>
namespace ec {
void applyGlobalDarkTheme(QApplication &app) {
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    QPalette palette;
    palette.setColor(QPalette::Window, QColor("#111318"));
    palette.setColor(QPalette::WindowText, QColor("#e9edf3"));
    palette.setColor(QPalette::Base, QColor("#181b22"));
    palette.setColor(QPalette::AlternateBase, QColor("#20242c"));
    palette.setColor(QPalette::ToolTipBase, QColor("#181b22"));
    palette.setColor(QPalette::ToolTipText, QColor("#f7f9fc"));
    palette.setColor(QPalette::Text, QColor("#e9edf3"));
    palette.setColor(QPalette::Button, QColor("#252a34"));
    palette.setColor(QPalette::ButtonText, QColor("#e7ebf1"));
    palette.setColor(QPalette::BrightText, QColor("#ffffff"));
    palette.setColor(QPalette::Link, QColor("#6874f5"));
    palette.setColor(QPalette::Highlight, QColor("#5865f2"));
    palette.setColor(QPalette::HighlightedText, QColor("#ffffff"));
    palette.setColor(QPalette::PlaceholderText, QColor("#8e98a8"));

    palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor("#6f7886"));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor("#6f7886"));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor("#6f7886"));
    app.setPalette(palette);

    app.setStyleSheet(R"(
        QDialog, QMessageBox, QInputDialog {
            background:#151820;
            color:#e9edf3;
        }
        QDialog QLabel, QMessageBox QLabel, QInputDialog QLabel {
            background:transparent;
            color:#e9edf3;
        }
        QDialog QLineEdit, QDialog QComboBox,
        QDialog QListWidget, QDialog QTextEdit, QDialog QPlainTextEdit,
        QInputDialog QLineEdit {
            background:#222630;
            color:#eef2f7;
            border:1px solid #323844;
            border-radius:9px;
            padding:9px 11px;
            selection-background-color:#5865f2;
            selection-color:#ffffff;
        }
        QDialog QListWidget::item {
            color:#e9edf3;
            padding:10px;
            border-radius:8px;
        }
        QDialog QListWidget::item:hover {
            background:#252b36;
        }
        QDialog QListWidget::item:selected {
            background:#2f3850;
            color:#ffffff;
        }
        QDialog QPushButton, QMessageBox QPushButton, QInputDialog QPushButton {
            background:#252a34;
            color:#f1f4f8;
            border:1px solid #343a46;
            border-radius:9px;
            padding:9px 14px;
            min-width:84px;
            font-weight:600;
        }
        QDialog QPushButton:hover, QMessageBox QPushButton:hover, QInputDialog QPushButton:hover {
            background:#303641;
        }
        QDialog QPushButton:default, QMessageBox QPushButton:default, QInputDialog QPushButton:default {
            background:#5865f2;
            color:#ffffff;
            border-color:#5865f2;
        }
        QDialog QPushButton:default:hover, QMessageBox QPushButton:default:hover, QInputDialog QPushButton:default:hover {
            background:#6874f5;
        }
        QDialogButtonBox {
            background:transparent;
        }
        QToolTip {
            background:#181b22;
            color:#f7f9fc;
            border:1px solid #323844;
            padding:5px;
        }
    )");
}
void applyThemePlugin(QApplication &app, const QString &path) {
    if (path.isEmpty()) return;
    QFile file(path);
    if (file.open(QIODevice::ReadOnly) && file.size() <= 2 * 1024 * 1024) {
        const auto bytes = file.read(2 * 1024 * 1024 + 1);
        if (bytes.size() <= 2 * 1024 * 1024)
            app.setStyleSheet(app.styleSheet() + "\n" + QString::fromUtf8(bytes));
    }
}
}
