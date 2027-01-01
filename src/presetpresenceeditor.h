// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "activitycatalog.h"
#include "moodcatalog.h"
#include "presetpresence.h"
#include <QComboBox>
#include <QCoreApplication>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>

class PresetPresenceEditor : public QWidget {
public:
    explicit PresetPresenceEditor(QWidget *parent) : QWidget(parent)
    {
        auto *grid = new QGridLayout(this);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setColumnStretch(1, 1);
        grid->setColumnStretch(2, 1);
        auto row = [this, grid](int index, const QString &label, QComboBox *box, QLineEdit *text) {
            auto *title = new QLabel(label, this);
            title->setBuddy(box);
            box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            box->setMinimumContentsLength(10);
            box->addItem(QCoreApplication::translate("PresetPresenceEditor", "Leave unchanged"));
            box->addItem(QCoreApplication::translate("PresetPresenceEditor", "Clear"));
            text->setPlaceholderText(QCoreApplication::translate("PresetPresenceEditor", "Description"));
            text->setEnabled(false);
            connect(box, qOverload<int>(&QComboBox::currentIndexChanged), text,
                    [text](int i) { text->setEnabled(i > 1); });
            grid->addWidget(title, index, 0);
            grid->addWidget(box, index, 1);
            grid->addWidget(text, index, 2);
        };
        row(0, QCoreApplication::translate("PresetPresenceEditor", "Mood"), mood, moodText);
        row(1, QCoreApplication::translate("PresetPresenceEditor", "Activity"), activity, activityText);
        for (const auto &e : MoodCatalog::instance()->entries())
            mood->addItem(e.text(), int(e.type()));
        const auto &entries = ActivityCatalog::instance()->entries();
        for (const auto &e : entries) {
            if (e.specificType() != Activity::UnknownSpecific)
                continue;
            auto add = [this, &e](const QString &title, Activity::SpecificType specific) {
                activity->addItem(title, int(e.type()));
                activity->setItemData(activity->count() - 1, int(specific), Qt::UserRole + 1);
            };
            add(e.text(), Activity::UnknownSpecific);
            for (const auto &s : entries) {
                if ((s.type() == e.type() && s.specificType() != Activity::UnknownSpecific)
                    || s.specificType() == Activity::Other)
                    add(e.text() + " — " + s.text(), s.specificType());
            }
        }
    }

    PresetPresence value() const
    {
        PresetPresence p;
        if (mood->currentIndex() == 1)
            p.mood.emplace();
        else if (mood->currentIndex() > 1)
            p.mood.emplace(Mood::Type(mood->currentData().toInt()), moodText->text());
        if (activity->currentIndex() == 1)
            p.activity.emplace();
        else if (activity->currentIndex() > 1)
            p.activity.emplace(Activity::Type(activity->currentData().toInt()),
                               Activity::SpecificType(activity->currentData(Qt::UserRole + 1).toInt()),
                               activityText->text());
        return p;
    }

    void setValue(const PresetPresence &p)
    {
        mood->setCurrentIndex(!p.mood ? 0 : p.mood->isNull() ? 1 : qMax(0, mood->findData(int(p.mood->type()))));
        moodText->setText(p.mood ? p.mood->text() : QString());
        activity->setCurrentIndex(p.activity && p.activity->isNull() ? 1 : 0);
        if (p.activity) {
            for (int i = 2; i < activity->count(); ++i) {
                if (activity->itemData(i).toInt() == p.activity->type()
                    && activity->itemData(i, Qt::UserRole + 1).toInt() == p.activity->specificType()) {
                    activity->setCurrentIndex(i);
                    break;
                }
            }
        }
        activityText->setText(p.activity ? p.activity->text() : QString());
    }

private:
    QComboBox *mood         = new QComboBox(this);
    QLineEdit *moodText     = new QLineEdit(this);
    QComboBox *activity     = new QComboBox(this);
    QLineEdit *activityText = new QLineEdit(this);
};
