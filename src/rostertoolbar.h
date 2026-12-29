#ifndef PSI_ROSTERTOOLBAR_H
#define PSI_ROSTERTOOLBAR_H

#include <QDomElement>
#include <QStringList>

namespace RosterToolbar {
inline QStringList defaultActions()
{
    return { "menu_options", "menu_add_contact", "show_activity", "view_groups", "menu_join_groupchat",
             "menu_disco", "menu_play_sounds", "menu_xml_console" };
}

inline void migrateActivity(QDomElement root)
{
    const auto roster = root.firstChildElement("options").firstChildElement("ui").firstChildElement("contactlist");
    // Once the profile has been saved, respect removal of the button too.
    if (!roster.firstChildElement("activity-mode").isNull())
        return;

    auto previous = defaultActions();
    previous.removeAll("show_activity");
    QDomElement before;
    const auto bars = roster.firstChildElement("toolbars");
    for (auto bar = bars.firstChildElement(); !bar.isNull(); bar = bar.nextSiblingElement()) {
        const auto actions = bar.firstChildElement("actions");
        QStringList names;
        QDomElement groups;
        for (auto item = actions.firstChildElement("item"); !item.isNull(); item = item.nextSiblingElement("item")) {
            const auto name = item.text();
            if (name == "show_activity")
                return;
            if (name == "view_groups")
                groups = item;
            names.append(name);
        }
        if (names == previous)
            before = groups;
    }
    if (!before.isNull()) {
        auto doc = root.ownerDocument();
        auto item = doc.createElement("item");
        item.appendChild(doc.createTextNode("show_activity"));
        before.parentNode().insertBefore(item, before);
    }
}
} // namespace RosterToolbar

#endif
