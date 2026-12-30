/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <QHash>
#include <QJsonObject>
#include <QPalette>
#include <QWidget>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QToolButton;
class QTabWidget;
class SchemePreview;

class ColorSchemeEditor final : public QWidget {
    Q_OBJECT
public:
    using Colors   = QHash<QString, QColor>;
    using Palettes = QHash<QString, Colors>;
    explicit ColorSchemeEditor(QWidget *controls, QWidget *parent);
    void    bind(const QString &key, QPalette::ColorRole role, QCheckBox *check, QToolButton *button);
    void    restore(const Palettes &current, const Palettes &defaults, const QString &desktop, const QString &saved,
                    const QPalette &desktopPalette = QPalette(), const QString &mode = { });
    QString mode() const;
    const Palettes &colors() const { return current_; }
    QString         savedSchemes() const;

signals:
    void changed();

private:
    struct Control {
        QPalette::ColorRole role;
        QCheckBox          *check;
        QToolButton        *button;
    };
    struct SchemeRow {
        QLabel         *label;
        QComboBox      *box;
        QPushButton    *edit;
        QVector<Colors> choices;
    };
    void                    editScheme(const QString &desktop);
    void                    updateMode(const QString &desktop);
    void                    loadSchemes(const QString &desktop);
    void                    syncScheme(const QString &desktop);
    void                    refresh();
    Colors                  resolve(Colors values) const;
    void                    choose(const QString &key);
    void                    saveCopy();
    void                    removeCopy();
    QHash<QString, Control> controls_;
    Palettes                current_, defaults_, drafts_;
    QJsonObject             saved_;
    QPalette                desktopPalette_;
    QString                 desktop_;
    QButtonGroup           *modes_;
    QHash<QString, SchemeRow> rows_;
    QPushButton            *remove_;
    SchemePreview          *preview_;
    QTabWidget             *tabs_;
    Colors                  resolved_;
};
