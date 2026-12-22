/*
 * activitydlg.cpp
 * Copyright (C) 2008  Armando Jagucki
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "activitydlg.h"

#include "activitycatalog.h"
#include "iconset.h"
#include "iris/xmpp_client.h"
#include "psiaccount.h"

ActivityDlg::ActivityDlg(QList<PsiAccount *> list) : QDialog(nullptr), pa_(list)
{
    setAttribute(Qt::WA_DeleteOnClose);
    if (pa_.isEmpty())
        close();
    ui_.setupUi(this);
    setWindowIcon(IconsetFactory::icon("activities/other").icon());
    setModal(false);

    connect(ui_.cb_general_type, &QComboBox::currentTextChanged, this, &ActivityDlg::loadSpecificActivities);
    connect(ui_.pb_cancel, &QPushButton::clicked, this, &ActivityDlg::close);
    connect(ui_.pb_ok, &QPushButton::clicked, this, &ActivityDlg::setActivity);

    ui_.cb_general_type->addItem(tr("<unset>"));
    PsiAccount    *pa = pa_.first();
    Activity::Type at = pa->activity().type();
    int            i  = 1;
    for (const ActivityCatalog::Entry &e : ActivityCatalog::instance()->entries()) {
        if (e.specificType() == Activity::UnknownSpecific) {
            // The entry e is for a 'general' type.
            ui_.cb_general_type->addItem(IconsetFactory::icon("activities/" + e.value()).icon(), e.text());
            if (e.type() == at) {
                ui_.cb_general_type->setCurrentIndex(i);
                loadSpecificActivities(ui_.cb_general_type->currentText());
            }
            i++;
        }
    }
    ui_.le_description->setText(pa->activity().text());
}

void ActivityDlg::loadSpecificActivities(const QString &generalActivityStr)
{
    ui_.cb_specific_type->clear();

    if (generalActivityStr == tr("<unset>")) {
        return;
    } else {
        ui_.cb_specific_type->addItem(tr("<unset>"));
        PsiAccount            *pa = pa_.first();
        Activity::SpecificType at = pa->activity().specificType();
        int                    i  = 1;
        ActivityCatalog       *ac = ActivityCatalog::instance();
        for (const ActivityCatalog::Entry &e : ac->entries()) {
            if (e.specificType() != Activity::UnknownSpecific) {
                // The entry e is for a 'specific' type.
                ActivityCatalog::Entry ge = ac->findEntryByText(generalActivityStr);
                if (e.type() == ge.type()) {
                    ui_.cb_specific_type->addItem(
                        IconsetFactory::icon("activities/" + ge.value() + "_" + e.value()).icon(), e.text());
                    if (e.specificType() == at) {
                        ui_.cb_specific_type->setCurrentIndex(i);
                    }
                    i++;
                }
            }
        }
    }

    ui_.cb_specific_type->addItem(tr("Other"));
}

void ActivityDlg::setActivity()
{
    QString generalActivityStr  = ui_.cb_general_type->currentText();
    QString specificActivityStr = ui_.cb_specific_type->currentText();

    Activity activity;
    if (generalActivityStr != tr("<unset>")) {
        auto *ac = ActivityCatalog::instance();
        const auto general = ac->findEntryByText(generalActivityStr).type();
        const auto specific = specificActivityStr == tr("<unset>") ? Activity::UnknownSpecific
                                                                   : ac->findEntryByText(specificActivityStr).specificType();
        activity = Activity(general, specific, ui_.le_description->text());
    }
    for (PsiAccount *pa : std::as_const(pa_))
        pa->publishPep(activity.toXml(*pa->client()->doc()));
    close();
}
