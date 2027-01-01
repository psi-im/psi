/*
 * psiiconset.cpp - the Psi iconset class
 * Copyright (C) 2001-2003  Justin Karneges, Michail Pishchagin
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

#include "psiiconset.h"

#include "anim.h"
#include "applicationinfo.h"
#include "clienticonrules.h"
#include "common.h"
#include "defaulticonset.h"
#include "fileutil.h"
#include "psievent.h"
#include "psioptions.h"
#include "userlist.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QIcon>
#include <QSet>
#include <QStandardPaths>
#include <QTextStream>

using namespace XMPP;

/*
 * Client icon lookup in client_icons.txt
 * See docs/client-icons.md for the discovery and cache workflow, rule
 * precedence, pack loading, local overrides and troubleshooting.
 *
 * Each line starts with an icon name from the selected pack, followed by
 * comma-separated alternatives. Each alternative starts with a prefix.
 * Every substring after a '#' must occur after that prefix, in any order.
 *
 * Example:
 *   psi-plus psi+,psi#fork,psi#plus
 *   psi-ny psi#ny
 *   psi psi
 *
 * "psiplus.com" does not start with the literal "psi+". Under "psi" it
 * matches the "plus" alternative, so it gets psi-plus. "psi fork" also
 * gets psi-plus. With psi#fork#plus instead, neither would match that
 * rule: both words are required, as in "psi plus fork".
 *
 * Longer prefixes are tried first. For a given prefix, rules with more
 * requirements come first, then file order breaks ties. Thus "psi ny"
 * selects psi-ny before the plain psi fallback.
 *
 * Iris prefers software and disco identity names. When neither is available,
 * CapsManager::clientName() derives a name from the caps node, for example
 * https://www.psi-im.org/helloworld/caps becomes psi-im.org/helloworld.
 * If the name doesn't match, UserListItem::findClient() also checks the
 * original host and path so rules ending in /caps still work.
 *
 * === How to add new icons ===
 * 1. Filter the XML console by the contact's full JID. Check the discovery
 *    response for the software name or <identity name="...">. If discovery
 *    was cached, inspect the <c node="..."> in the contact's presence.
 * 2. Choose a distinctive lowercase prefix (e.g. "theclient") and add
 *    "theclient theclient" to client_icons.txt. For shared prefixes use
 *    a distinguishing substring, e.g. "theclient theclient#edition".
 * 3. Add the matching clients/theclient icon to the appropriate pack.
 *    Keep the bundled set small. Larger packs live in the resources repo.
 *    For bundled icons update icondef.xml and iconsets.qrc as well.
 */

//----------------------------------------------------------------------------
// PsiIconset
//----------------------------------------------------------------------------

class PsiIconset::Private {
private:
    PsiIconset *psi;

public:
    Iconset                system, moods, clients, activities, affiliations;
    ClientIconRules::Map   client2icon;
    QString                cur_system, cur_status, cur_moods, cur_clients, cur_activity, cur_affiliations;
    QStringList            cur_emoticons;
    QMap<QString, QString> cur_service_status;
    QMap<QString, QString> cur_custom_status;
    struct StatusIconsets {
        struct IconsetItem {
            QRegularExpression regexp;
            QString            iconset;
        };
        bool               useServicesIcons = false;
        QList<IconsetItem> list;
        QList<IconsetItem> customList;
    } status_icons;

    Private(PsiIconset *_psi) { psi = _psi; }

    QString iconsetPath(QString name, Iconset::Format format = Iconset::Format::Psi, bool silent = false)
    {
        if (format == Iconset::Format::Psi) {
            const auto &dataDirs = ApplicationInfo::dataDirs();
            for (const QString &d : dataDirs) {
                QString   fileName = d + "/iconsets/" + name;
                QFileInfo fi(fileName);
                if (fi.exists()) {
                    return fileName;
                }
            }
        } else if (format == Iconset::Format::KdeEmoticons) {
            const auto &dataDirs = QStandardPaths::locateAll(
                QStandardPaths::GenericDataLocation, QLatin1String("emoticons"), QStandardPaths::LocateDirectory);
            for (const QString &d : dataDirs) {
                QString   fileName = d + "/" + name;
                QFileInfo fi(fileName);
                if (fi.exists()) {
                    return fileName;
                }
            }
        }

        if (!silent) {
            qWarning("PsiIconset::Private::iconsetPath(\"%s\"): not found", qPrintable(name));
        }
        return QString();
    }

    void stripFirstAnimFrame(Iconset &is)
    {
        QListIterator<PsiIcon *> it = is.iterator();
        while (it.hasNext()) {
            it.next()->stripFirstAnimFrame();
        }
    }

    void loadIconset(Iconset &to, const Iconset &from)
    {
        QListIterator<PsiIcon *> it = from.iterator();
        while (it.hasNext()) {
            PsiIcon *icon = it.next();

            if (icon && !icon->name().isEmpty()) {
                PsiIcon *toIcon = const_cast<PsiIcon *>(to.icon(icon->name()));
                if (toIcon) {
                    bool b  = toIcon->blockSignals(true);
                    *toIcon = *icon;
                    toIcon->blockSignals(b);
                } else
                    to.setIcon(icon->name(), *icon);
            }
        }

        to.setInformation(from);
    }

    PsiIcon *jid2icon(const Jid &jid, const QString &iconName)
    {
        // first level -- global default icon
        PsiIcon *icon = const_cast<PsiIcon *>(IconsetFactory::iconPtr(iconName));

        // second level -- transport icon
        if (jid.node().isEmpty() || status_icons.useServicesIcons) {
            for (const StatusIconsets::IconsetItem &item : std::as_const(status_icons.list)) {
                if (item.regexp.pattern().isEmpty() ? jid.node().isEmpty()
                                                    : (item.regexp.match(jid.domain()).hasMatch())) {
                    auto isIt = psi->roster.find(item.iconset);
                    if (isIt != psi->roster.end()) {
                        PsiIcon *i = const_cast<PsiIcon *>(isIt->icon(iconName));
                        if (i) {
                            icon = i;
                            break;
                        }
                    }
                }
            }
        }

        // third level -- custom icons
        for (const StatusIconsets::IconsetItem &item : std::as_const(status_icons.customList)) {
            if (item.regexp.match(jid.bare()).hasMatch()) {
                auto isIt = psi->roster.find(item.iconset);
                if (isIt != psi->roster.end()) {
                    PsiIcon *i = const_cast<PsiIcon *>(isIt->icon(iconName));
                    if (i) {
                        icon = i;
                        break;
                    }
                }
            }
        }

        return icon;
    }

    Iconset systemIconset(bool *ok)
    {
        Iconset def;
        *ok = DefaultIconset::loadSystem(def, ApplicationInfo::sname());

        if (PsiOptions::instance()->getOption("options.iconsets.system").toString() != "default") {
            Iconset is;
            is.load(iconsetPath("system/" + PsiOptions::instance()->getOption("options.iconsets.system").toString()));

            loadIconset(def, is);
        }

        DefaultIconset::addLegacyLogoAliases(def);
        stripFirstAnimFrame(def);

        return def;
    }

    bool    systemPresence = false;
    QString presenceTheme;

    static bool useSystemPresence()
    {
#ifdef Q_OS_LINUX
        return PsiOptions::instance()->getOption("options.iconsets.system-presence").toBool();
#else
        return false;
#endif
    }

    Iconset defaultRosterIconset(bool *ok)
    {
        Iconset def;
        *ok = def.load(":/iconsets/roster/default");

        if (PsiOptions::instance()->getOption("options.iconsets.status").toString() != "default") {
            Iconset is;
            is.load(iconsetPath("roster/" + PsiOptions::instance()->getOption("options.iconsets.status").toString()));

            loadIconset(def, is);
        }

        stripFirstAnimFrame(def);

        systemPresence = useSystemPresence();
        presenceTheme  = QIcon::themeName();
        if (systemPresence) {
            static const struct {
                const char *name;
                const char *themeIcon;
            } icons[] = { { "status/online", "user-available" }, { "status/away", "user-away" },
                          { "status/xa", "user-idle" },          { "status/offline", "user-offline" },
                          { "status/dnd", "user-busy" },         { "status/invisible", "user-invisible" } };
            for (const auto &entry : icons) {
                const auto name = QString::fromLatin1(entry.themeIcon);
                // Avoid Qt's generic "user" fallback for missing presence icons.
                if (!QIcon::hasThemeIcon(name))
                    continue;
                const auto pixmap = QIcon::fromTheme(name).pixmap(def.iconSize());
                if (pixmap.isNull())
                    continue;
                PsiIcon icon;
                icon.setName(QString::fromLatin1(entry.name));
                icon.setImpix(Impix(pixmap));
                def.setIcon(icon.name(), icon);
            }
        }

        return def;
    }

    Iconset moodsIconset(bool *ok)
    {
        Iconset def;
        *ok = def.load(iconsetPath("moods/default"));

        if (PsiOptions::instance()->getOption("options.iconsets.moods").toString() != "default") {
            Iconset is;
            is.load(iconsetPath("moods/" + PsiOptions::instance()->getOption("options.iconsets.moods").toString()));

            loadIconset(def, is);
        }

        stripFirstAnimFrame(def);

        return def;
    }

    Iconset activityIconset(bool *ok)
    {
        Iconset def;
        *ok = def.load(iconsetPath("activities/default"));

        if (PsiOptions::instance()->getOption("options.iconsets.activities").toString() != "default") {
            Iconset is;
            is.load(iconsetPath("activities/"
                                + PsiOptions::instance()->getOption("options.iconsets.activities").toString()));

            loadIconset(def, is);
        }

        stripFirstAnimFrame(def);

        return def;
    }

    Iconset clientsIconset(bool *ok)
    {
        Iconset def;
        *ok = def.load(iconsetPath("clients/default"));

        if (PsiOptions::instance()->getOption("options.iconsets.clients").toString() != "default") {
            Iconset is;
            is.load(iconsetPath("clients/" + PsiOptions::instance()->getOption("options.iconsets.clients").toString()));

            loadIconset(def, is);
        }

        stripFirstAnimFrame(def);

        return def;
    }

    Iconset affiliationsIconset(bool *ok)
    {
        Iconset def;
        *ok = def.load(iconsetPath("affiliations/default"));

        if (PsiOptions::instance()->getOption("options.iconsets.affiliations").toString() != "default") {
            Iconset is;
            is.load(iconsetPath("affiliations/"
                                + PsiOptions::instance()->getOption("options.iconsets.affiliations").toString()));

            loadIconset(def, is);
        }

        stripFirstAnimFrame(def);

        return def;
    }

    QList<Iconset> emoticons()
    {
        QList<Iconset> emo;

        const auto names = PsiOptions::instance()->getOption("options.iconsets.emoticons").toStringList();
        for (const QString &name : names) {
            auto isPath = iconsetPath("emoticons/" + name, Iconset::Format::Psi, true);

            if (!isPath.isEmpty()) {
                Iconset is;
                if (is.load(iconsetPath("emoticons/" + name))) {
                    is.addToFactory();
                    emo.append(is);
                    continue;
                }
            }

            Iconset is;
            if (is.load(iconsetPath(name, Iconset::Format::KdeEmoticons), Iconset::Format::KdeEmoticons)) {
                is.addToFactory();
                emo.append(is);
            }
        }

        return emo;
    }
};

PsiIconset::PsiIconset() : QObject(QCoreApplication::instance())
{
    d = new Private(this);
    d->status_icons.useServicesIcons
        = PsiOptions::instance()->getOption("options.ui.contactlist.use-transport-icons").toBool();
    connect(PsiOptions::instance(), SIGNAL(optionChanged(const QString &)), SLOT(optionChanged(const QString &)));
    connect(PsiOptions::instance(), SIGNAL(destroyed()), SLOT(reset()));
}

PsiIconset::~PsiIconset() { delete d; }

void PsiIconset::reset()
{
    delete instance_;
    instance_ = nullptr;
    IconsetFactory::reset();
}

bool PsiIconset::loadSystem()
{
    bool    ok         = true;
    QString cur_system = PsiOptions::instance()->getOption("options.iconsets.system").toString();
    if (d->cur_system != cur_system) {
        Iconset sys = d->systemIconset(&ok);

        if (sys.iconSize() != d->system.iconSize()) {
            emit systemIconsSizeChanged(sys.iconSize());
        }

        d->loadIconset(d->system, sys);

        // d->system = d->systemIconset();
        d->system.addToFactory();

        d->cur_system = cur_system;
    }

    return ok;
}

bool PsiIconset::loadRoster()
{
    // load roster
    roster.clear();

    // default roster iconset
    bool    ok;
    Iconset def = d->defaultRosterIconset(&ok);
    def.addToFactory();
    roster.insert(PsiOptions::instance()->getOption("options.iconsets.status").toString(), def);

    d->cur_status = PsiOptions::instance()->getOption("options.iconsets.status").toString();

    // load only necessary roster iconsets
    QSet<QString> rosterIconsets;
    d->cur_service_status.clear();

    const auto &services = PsiOptions::instance()->mapKeyList("options.iconsets.service-status");
    for (const QVariant &service : services) {
        QString val = PsiOptions::instance()
                          ->getOption(*PsiOptions::instance()->mapLookup("options.iconsets.service-status", service)
                                      + ".iconset")
                          .toString();
        if (val.isEmpty())
            continue;
        rosterIconsets << val;
        d->cur_service_status.insert(service.toString(), val);
    }

    QStringList customicons = PsiOptions::instance()->getChildOptionNames("options.iconsets.custom-status", true, true);
    d->cur_custom_status.clear();
    for (const QString &base : std::as_const(customicons)) {
        QString regexp  = PsiOptions::instance()->getOption(base + ".regexp").toString();
        QString iconset = PsiOptions::instance()->getOption(base + ".iconset").toString();
        rosterIconsets << iconset;
        d->cur_custom_status.insert(regexp, iconset);
    }

    for (const QString &it2 : std::as_const(rosterIconsets)) {
        if (it2 == PsiOptions::instance()->getOption("options.iconsets.status").toString()) {
            continue;
        }

        Iconset is;
        if (is.load(d->iconsetPath("roster/" + it2))) {
            is.addToFactory();
            d->stripFirstAnimFrame(is);
            roster.insert(it2, is);
        }
    }

    return ok;
}

void PsiIconset::loadEmoticons()
{
    QStringList cur_emoticons = PsiOptions::instance()->getOption("options.iconsets.emoticons").toStringList();
    if (d->cur_emoticons != cur_emoticons) {
        emoticons.clear();
        emoticons = d->emoticons();

        d->cur_emoticons = cur_emoticons;
        emit emoticonsChanged();
    } else if (cur_emoticons.isEmpty()) // enable emoji font emoticons
        emit emoticonsChanged();
}

bool PsiIconset::loadMoods()
{
    bool    ok        = true;
    QString cur_moods = PsiOptions::instance()->getOption("options.iconsets.moods").toString();
    if (d->cur_moods != cur_moods) {
        Iconset moods = d->moodsIconset(&ok);
        d->loadIconset(d->moods, moods);
        d->moods.addToFactory();

        d->cur_moods = cur_moods;
    }

    return ok;
}

bool PsiIconset::loadActivity()
{
    bool    ok           = true;
    QString cur_activity = PsiOptions::instance()->getOption("options.iconsets.activities").toString();
    if (d->cur_activity != cur_activity) {
        Iconset activities = d->activityIconset(&ok);
        d->loadIconset(d->activities, activities);
        d->activities.addToFactory();

        d->cur_activity = cur_activity;
    }

    return ok;
}

bool PsiIconset::loadClients()
{
    bool    ok          = true;
    QString cur_clients = PsiOptions::instance()->getOption("options.iconsets.clients").toString();
    if (d->cur_clients != cur_clients) {
        Iconset clients = d->clientsIconset(&ok);
        d->loadIconset(d->clients, clients);
        d->clients.addToFactory();

        QSet<QString> iconNames;
        auto          it = clients.iterator();
        while (it.hasNext()) {
            iconNames.insert(it.next()->name().section('/', 1, 1));
        }

        ClientIconRules::Map cm;

        auto readClientsDesc = [&](const QString &filePath) {
            QStringList lines = FileUtil::readFileLines(filePath);
            if (lines.isEmpty())
                return false;
            cm = ClientIconRules::parse(lines, iconNames);
            return true;
        };

        auto customPath = PsiOptions::instance()->getOption("options.iconsets.clients-capsfile").toString();
        if (customPath.isEmpty() || !readClientsDesc(customPath)) {
            QStringList dirs = ApplicationInfo::dataDirs();
            for (const auto &dataDir : std::as_const(dirs))
                if (readClientsDesc(dataDir + QLatin1String("/client_icons.txt")))
                    break;
        }

        if (cm.isEmpty()) {
            qWarning("Failed to read client_icons.txt. Clients detection won't work");
        }
        d->client2icon = cm;
        d->cur_clients = cur_clients;
    }

    return ok;
}

bool PsiIconset::loadAffiliations()
{
    bool    ok               = true;
    QString cur_affiliations = PsiOptions::instance()->getOption("options.iconsets.affiliations").toString();
    if (d->cur_affiliations != cur_affiliations) {
        Iconset affiliations = d->affiliationsIconset(&ok);
        d->loadIconset(d->affiliations, affiliations);
        d->affiliations.addToFactory();

        d->cur_affiliations = cur_affiliations;
    }

    return ok;
}

void PsiIconset::loadStatusIconDefinitions()
{
    d->status_icons.list.clear();
    d->status_icons.customList.clear();

    auto *options = PsiOptions::instance();
    // Map known service names to their regex patterns to eliminate branching overhead and simplify maintenance
    static const QHash<QString, QString> servicePatterns = {
        { "disk", "^disk" },
        { "gadugadu", "^gg" },
        { "telegram", "^telegram" },
        { "irc", "^irc" },
        { "xmpp", "^j2j|^xmpp\\.[a-z1-9]+\\..*" },
        { "muc", "^conference|^rooms" },
        { "rss", "^rss" },
        { "sms", "^sms" },
        { "smtp", "^smtp" },
        { "vkontakte", "^vk.com|^vkontakte|^vk-t" },
        { "weather", "^weather|^gism" }
    };

    const auto &servicesV = options->mapKeyList("options.iconsets.service-status");
    for (const QVariant &serviceV : servicesV) {
        const QString service = serviceV.toString();
        const auto    patternIt = servicePatterns.constFind(service);
        if (patternIt != servicePatterns.constEnd()) {
            auto mapPath = options->mapLookup("options.iconsets.service-status", service);
            if (mapPath) {
                PsiIconset::Private::StatusIconsets::IconsetItem item;
                item.regexp  = QRegularExpression(patternIt.value());
                item.iconset = options->getOption(*mapPath + ".iconset").toString();
                d->status_icons.list.append(item);
            }
        }
    }

    // default transport icon set
    auto transportMapOptionsPath = options->mapLookup("options.iconsets.service-status", "transport");
    if (transportMapOptionsPath) {
        PsiIconset::Private::StatusIconsets::IconsetItem item;
        item.iconset = options->getOption(*transportMapOptionsPath + ".iconset").toString();
        d->status_icons.list.append(item);
    }

    // custom icon sets
    const auto customStatusNames = options->getChildOptionNames("options.iconsets.custom-status", true, true);
    for (const QString &base : customStatusNames) {
        PsiIconset::Private::StatusIconsets::IconsetItem item;
        item.regexp = QRegularExpression(options->getOption(base + ".regexp").toString());
        if (item.regexp.isValid()) {
            item.iconset = options->getOption(base + ".iconset").toString();
            d->status_icons.customList.append(item);
        }
    }
}

bool PsiIconset::loadAll()
{
    if (!loadSystem() || !loadRoster())
        return false;

    loadEmoticons();
    loadMoods();
    loadActivity();
    loadClients();
    loadAffiliations();
    loadStatusIconDefinitions();
    return true;
}

void PsiIconset::optionChanged(const QString &option)
{
    if (option == "options.iconsets.system") {
        loadSystem();
    } else if (option == "options.iconsets.emoticons") {
        loadEmoticons();
    } else if (option == "options.iconsets.moods") {
        loadMoods();
    } else if (option == "options.iconsets.activities") {
        loadActivity();
    } else if (option == "options.iconsets.clients") {
        loadClients();
    } else if (option == "options.iconsets.affiliations") {
        loadAffiliations();
    } else if (option == "options.ui.contactlist.use-transport-icons") {
        d->status_icons.useServicesIcons
            = PsiOptions::instance()->getOption("options.ui.contactlist.use-transport-icons").toBool();
    }

    // currently we rely on PsiCon calling reloadRoster() when
    // all options are already applied. otherwise we risk the chance
    // being called too many times

    // else if (option == "options.iconsets.status"                   ||
    //          option.startsWith("options.iconsets.service-status.") ||
    //          option.startsWith("options.iconsets.custom-status."))
    // {
    //     reloadRoster();
    // }
}

void PsiIconset::reloadRoster()
{
    bool    ok;
    QString cur_status = PsiOptions::instance()->getOption("options.iconsets.status").toString();
    // default roster iconset
    if (d->cur_status != cur_status || d->systemPresence != d->useSystemPresence()
        || (d->systemPresence && d->presenceTheme != QIcon::themeName())) {
        Iconset newDef = d->defaultRosterIconset(&ok);
        Iconset oldDef = roster[d->cur_status];

        if (oldDef.iconSize() != newDef.iconSize())
            emit rosterIconsSizeChanged(newDef.iconSize());

        d->loadIconset(oldDef, newDef);

        roster.remove(d->cur_status);

        roster.insert(cur_status, oldDef);
        d->cur_status = cur_status;
    }

    QMap<QString, QString> cur_service_status;
    QMap<QString, QString> cur_custom_status;

    const auto &services = PsiOptions::instance()->mapKeyList("options.iconsets.service-status");
    for (const QVariant &service : services) {
        QString val = PsiOptions::instance()
                          ->getOption(*PsiOptions::instance()->mapLookup("options.iconsets.service-status", service)
                                      + ".iconset")
                          .toString();
        if (val.isEmpty())
            continue;
        cur_service_status.insert(service.toString(), val);
    }

    QStringList customicons = PsiOptions::instance()->getChildOptionNames("options.iconsets.custom-status", true, true);
    for (const QString &base : std::as_const(customicons)) {
        QString regexp  = PsiOptions::instance()->getOption(base + ".regexp").toString();
        QString iconset = PsiOptions::instance()->getOption(base + ".iconset").toString();
        cur_custom_status.insert(regexp, iconset);
    }

    // service&custom roster iconsets
    if (operator!=(d->cur_service_status, cur_service_status) || operator!=(d->cur_custom_status, cur_custom_status)) {
        QStringList rosterIconsets;

        QMap<QString, QString>::Iterator it = cur_service_status.begin();
        for (; it != cur_service_status.end(); ++it)
            if (!rosterIconsets.contains(it.value()))
                rosterIconsets << it.value();

        it = cur_custom_status.begin();
        for (; it != cur_custom_status.end(); ++it)
            if (!rosterIconsets.contains(it.value()))
                rosterIconsets << it.value();

        QStringList::Iterator it2 = rosterIconsets.begin();
        for (; it2 != rosterIconsets.end(); ++it2) {
            if (*it2 == PsiOptions::instance()->getOption("options.iconsets.status").toString())
                continue;

            Iconset is;
            if (is.load(d->iconsetPath("roster/" + *it2))) {
                d->stripFirstAnimFrame(is);
                auto oldisIt = roster.find(*it2);

                if (oldisIt != roster.end())
                    d->loadIconset(oldisIt.value(), is);
                else {
                    is.addToFactory();
                    roster.insert(*it2, is);
                }
            }
        }

        bool clear = false;
        while (!clear) {
            clear = true;

            QMutableHashIterator<QString, Iconset> it3(roster);
            while (it3.hasNext()) {
                it3.next();
                QString name = it3.key();
                if (name == PsiOptions::instance()->getOption("options.iconsets.status").toString())
                    continue;

                if (!rosterIconsets.contains(name)) {
                    // remove redundant iconset
                    it3.remove();
                    clear = false;
                    break;
                }
            }
        }

        d->cur_service_status = cur_service_status;
        d->cur_custom_status  = cur_custom_status;
    }
}

PsiIcon *PsiIconset::event2icon(const PsiEvent::Ptr &e)
{
    QString icon;
    if (e->type() == PsiEvent::Message) {
        MessageEvent::Ptr me = e.staticCast<MessageEvent>();
        const Message     dm = me->message().displayMessage();
        if (dm.type() == Message::Type::Headline)
            icon = "psi/headline";
        else if (dm.type() == Message::Type::Chat || dm.type() == Message::Type::Groupchat)
            icon = "psi/chat";
        else if (dm.type() == Message::Type::Error)
            icon = "psi/system";
        else
            icon = "psi/message";
    } else if (e->type() == PsiEvent::File) {
        icon = "psi/file";
    } else if (e->type() == PsiEvent::AvCallType) {
        icon = "psi/call";
    } else {
        icon = "psi/system";
    }

    return d->jid2icon(e->from(), icon);
}

QString status2name(int s)
{
    switch (s) {
    case STATUS_OFFLINE:
        return QStringLiteral("status/offline");
    case STATUS_AWAY:
        return QStringLiteral("status/away");
    case STATUS_XA:
        return QStringLiteral("status/xa");
    case STATUS_DND:
        return QStringLiteral("status/dnd");
    case STATUS_INVISIBLE:
        return QStringLiteral("status/invisible");
    case STATUS_CHAT:
        return QStringLiteral("status/chat");
    case STATUS_ASK:
        return QStringLiteral("status/ask");
    case STATUS_NOAUTH:
        return QStringLiteral("status/noauth");
    case STATUS_ERROR:
        return QStringLiteral("status/error");
    case STATUS_CONNECT:
        return QStringLiteral("psi/connect");
    case STATUS_ONLINE:
    default:
        return QStringLiteral("status/online");
    }
}

PsiIcon *PsiIconset::statusPtr(int s) { return const_cast<PsiIcon *>(IconsetFactory::iconPtr(status2name(s))); }

PsiIcon PsiIconset::status(int s)
{
    PsiIcon *icon = statusPtr(s);
    if (icon)
        return *icon;
    return PsiIcon();
}

PsiIcon *PsiIconset::statusPtr(const XMPP::Status &s) { return statusPtr(makeSTATUS(s)); }

PsiIcon PsiIconset::status(const XMPP::Status &s) { return status(makeSTATUS(s)); }

const PsiIcon *PsiIconset::transportStatusPtr(QString name, int s)
{
    const PsiIcon *icon = nullptr;

    QVariantList serviceicons = PsiOptions::instance()->mapKeyList("options.iconsets.service-status");
    if (serviceicons.contains(name)) {
        auto it = roster.find(
            PsiOptions::instance()
                ->getOption(*PsiOptions::instance()->mapLookup("options.iconsets.service-status", name) + ".iconset")
                .toString());
        if (it != roster.end()) {
            icon = it->icon(status2name(s));
        }
    }

    if (!icon)
        icon = statusPtr(s);

    return icon;
}

const PsiIcon *PsiIconset::transportStatusPtr(QString name, const XMPP::Status &s)
{
    return transportStatusPtr(name, makeSTATUS(s));
}

PsiIcon PsiIconset::transportStatus(QString name, int s)
{
    auto icon = transportStatusPtr(name, s);
    if (icon)
        return *icon;
    return {};
}

PsiIcon PsiIconset::transportStatus(QString name, const XMPP::Status &s)
{
    auto icon = transportStatusPtr(name, s);
    if (icon)
        return *icon;
    return {};
}

PsiIcon *PsiIconset::statusPtr(const XMPP::Jid &jid, int s) { return d->jid2icon(jid, status2name(s)); }

PsiIcon *PsiIconset::statusPtr(const XMPP::Jid &jid, const XMPP::Status &s) { return statusPtr(jid, makeSTATUS(s)); }

PsiIcon PsiIconset::status(const XMPP::Jid &jid, int s)
{
    PsiIcon *icon = statusPtr(jid, s);
    if (icon)
        return *icon;
    return PsiIcon();
}

PsiIcon PsiIconset::status(const XMPP::Jid &jid, const XMPP::Status &s)
{
    PsiIcon *icon = statusPtr(jid, s);
    if (icon)
        return *icon;
    return PsiIcon();
}

PsiIcon *PsiIconset::statusPtr(UserListItem *u)
{
    if (!u)
        return nullptr;

    int s = 0;
    if (!u->presenceError().isEmpty())
        s = STATUS_ERROR;
    else if (u->isTransport()) {
        if (u->isAvailable())
            s = makeSTATUS((*(u->priority())).status());
        else
            s = STATUS_OFFLINE;
    } else if (u->ask() == "subscribe" && !u->isAvailable() && !u->isTransport())
        s = STATUS_ASK;
    else if ((u->subscription().type() == Subscription::From || u->subscription().type() == Subscription::None)
             && !u->isAvailable() && !u->isPrivate())
        s = STATUS_NOAUTH;
    else if (!u->isAvailable())
        s = STATUS_OFFLINE;
    else
        s = makeSTATUS((*(u->priority())).status());

    return statusPtr(u->jid(), s);
}

PsiIcon PsiIconset::status(UserListItem *u)
{
    PsiIcon *icon = statusPtr(u);
    if (icon)
        return *icon;
    return PsiIcon();
}

const Iconset &PsiIconset::system() const { return d->system; }

void PsiIconset::stripFirstAnimFrame(Iconset &is) { d->stripFirstAnimFrame(is); }

void PsiIconset::removeAnimation(Iconset &is)
{
    QListIterator<PsiIcon *> it = is.iterator();
    while (it.hasNext()) {
        it.next()->removeAnim(false);
    }
}

QString PsiIconset::caps2client(const QString &name) { return ClientIconRules::match(d->client2icon, name); }

PsiIconset *PsiIconset::instance()
{
    if (!instance_)
        instance_ = new PsiIconset();
    return instance_;
}

PsiIconset *PsiIconset::instance_ = nullptr;
