// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QFont>
#include <QObject>
#include <QVariant>

// Isolate the real roster header from the application profile.
class PsiOptions : public QObject {
    Q_OBJECT
public:
    static PsiOptions *instance()
    {
        static PsiOptions options;
        return &options;
    }

    QVariant getOption(const QString &key) const
    {
        if (key == QLatin1String("options.ui.look.font.contactlist"))
            return font.toString();
        if (key.endsWith(QLatin1String(".size")))
            return 48;
        return 0;
    }

    QFont font;

signals:
    void optionChanged(const QString &key);
};
