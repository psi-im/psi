/*
 * statuspreset.cpp
 * Copyright (C) 2006  Remko Troncon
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

#include "statuspreset.h"

#include "activitycatalog.h"
#include "maybe.h"
#include "moodcatalog.h"
#include "psioptions.h"

#include <QString>

//-----------------------------------------------------------------------------
// StatusPreset
//-----------------------------------------------------------------------------

StatusPreset::StatusPreset() : name_(""), message_(""), status_(XMPP::Status::Away) { }

StatusPreset::StatusPreset(QString name, QString message, XMPP::Status::Type status) :
    name_(name), message_(message), status_(status)
{
}

StatusPreset::StatusPreset(QString name, int priority, QString message, XMPP::Status::Type status) :
    name_(name), message_(message), status_(status)
{
    setPriority(priority);
}

StatusPreset::StatusPreset(const QDomElement &el) : name_(""), message_(""), status_(XMPP::Status::Away)
{
    fromXml(el);
}

QString StatusPreset::name() const { return name_; }

void StatusPreset::setName(const QString &name) { name_ = name; }

QString StatusPreset::message() const { return message_; }

void StatusPreset::setMessage(const QString &message) { message_ = message; }

XMPP::Status::Type StatusPreset::status() const { return status_; }

void StatusPreset::setStatus(XMPP::Status::Type status) { status_ = status; }

Maybe<int> StatusPreset::priority() const { return priority_; }

void StatusPreset::setPriority(int priority) { priority_ = Maybe<int>(priority); }

void StatusPreset::setPriority(const QString &priority)
{
    bool ok = false;
    int  p  = priority.toInt(&ok);
    if (ok)
        setPriority(p);
    else
        clearPriority();
}

void StatusPreset::clearPriority() { priority_ = Maybe<int>(); }

QDomElement StatusPreset::toXml(QDomDocument &doc) const
{
    QDomElement preset = doc.createElement("preset");
    QDomText    text   = doc.createTextNode(message());
    preset.appendChild(text);

    preset.setAttribute("name", name());
    if (priority_.hasValue())
        preset.setAttribute("priority", priority_.value());
    preset.setAttribute("status", XMPP::Status(status()).typeString());
    return preset;
}

void StatusPreset::fromXml(const QDomElement &el)
{
    // FIXME: This is the old format. Should be removed in the future
    if (el.tagName() == "item") {
        setName(el.attribute("name"));
        setMessage(el.text());
        return;
    }

    if (el.isNull() || el.tagName() != "preset")
        return;

    setName(el.attribute("name"));
    setMessage(el.text());
    if (el.hasAttribute("priority"))
        setPriority(el.attribute("priority").toInt());

    XMPP::Status status;
    status.setType(el.attribute("status", "away"));
    setStatus(status.type());
}

void StatusPreset::filterStatus()
{
    PsiOptions *o = PsiOptions::instance();
    switch (status_) {
    case XMPP::Status::FFC:
        if (!o->getOption("options.ui.menu.status.chat").toBool()) {
            status_ = XMPP::Status::Online;
        }
        break;
    case XMPP::Status::XA:
        if (!o->getOption("options.ui.menu.status.xa").toBool()) {
            status_ = XMPP::Status::Away;
        }
        break;
    case XMPP::Status::Invisible:
        if (!o->getOption("options.ui.menu.status.invisible").toBool()) {
            status_ = XMPP::Status::DND;
        }
        break;
    default:
        break;
    }
}

QString StatusPreset::defaultKey(XMPP::Status::Type type)
{
    return QStringLiteral("options.status.default-presets.") + XMPP::Status(type).typeString();
}

StatusPreset StatusPreset::defaultFor(OptionsTree *options, XMPP::Status::Type type)
{
    const auto   name = options->getOption(defaultKey(type), QString()).toString();
    StatusPreset preset;
    if (!name.isEmpty())
        preset.fromOptions(options, name);
    return !preset.name().isEmpty() && preset.status() == type ? preset : StatusPreset();
}

void StatusPreset::toOptions(OptionsTree *o)
{
    QString base = o->mapPut("options.status.presets", name());
    if (presence.mood)
        o->setOption(base + ".mood", QStringList { presence.mood->typeValue(), presence.mood->text() });
    else
        o->removeOption(base + ".mood");
    if (presence.activity)
        o->setOption(base + ".activity",
                     QStringList { presence.activity->isNull() ? QString() : presence.activity->typeValue(),
                                   presence.activity->specificType() == Activity::UnknownSpecific
                                       ? QString()
                                       : presence.activity->specificTypeValue(),
                                   presence.activity->text() });
    else
        o->removeOption(base + ".activity");
    o->setOption(base + ".message", message());
    o->setOption(base + ".status", XMPP::Status(status()).typeString());
    o->setOption(base + ".force-priority", priority().hasValue());
    if (priority().hasValue()) {
        o->setOption(base + ".priority", priority().value());
    }
}

void StatusPreset::fromOptions(OptionsTree *o, QString name)
{
    presence = { };
    clearPriority();
    auto path = o->mapLookup("options.status.presets", name);
    if (path) {
        const auto mood = o->getOption(*path + ".mood", QStringList()).toStringList();
        if (mood.size() == 2) {
            const auto entry = MoodCatalog::instance()->findEntryByValue(mood.at(0));
            if (mood.at(0).isEmpty() || !entry.isNull())
                presence.mood.emplace(entry.type(), mood.at(1));
        }
        const auto activity = o->getOption(*path + ".activity", QStringList()).toStringList();
        if (activity.size() == 3) {
            auto      *catalog  = ActivityCatalog::instance();
            const auto general  = catalog->findEntryByValue(activity.at(0));
            const auto specific = catalog->findEntryByValue(activity.at(1));
            if ((activity.at(0).isEmpty() && activity.at(1).isEmpty())
                || (general.type() != Activity::Unknown && general.specificType() == Activity::UnknownSpecific
                    && (activity.at(1).isEmpty() || specific.specificType() == Activity::Other
                        || (specific.type() == general.type()
                            && specific.specificType() != Activity::UnknownSpecific))))
                presence.activity.emplace(general.type(), specific.specificType(), activity.at(2));
        }
        name_              = name;
        bool forcePriority = o->getOption(*path + ".force-priority").toBool();
        message_           = o->getOption(*path + ".message").toString();
        status_            = XMPP::Status::txt2type(o->getOption(*path + ".status").toString());
        if (forcePriority)
            priority_ = o->getOption(*path + ".priority").toInt();
    }
}
