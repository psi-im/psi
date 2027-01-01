/*
 * psioptions.cpp - Psi options class
 * Copyright (C) 2006  Kevin Smith, Remko Troncon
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

#include "psioptions.h"
#include "rostertoolbar.h"

#include "applicationinfo.h"
#include "atomicxmlfile/atomicxmlfile.h"
#include "common.h"
#ifdef PSI_PLUGINS
#include "pluginmanager.h"
#endif
#include "iris/xmpp_client.h"
#include "iris/xmpp_jid.h"
#include "iris/xmpp_task.h"
#include "iris/xmpp_xmlcommon.h"
#include "psiactionlist.h"
#include "psitoolbar.h"
#include "statuspreset.h"
#include "widgets/EmojiSupport.h"

#include <QCoreApplication>
#include <QDomDocument>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QKeySequence>
#include <QTimer>

using namespace XMPP;

// ----------------------------------------------------------------------------

class OptionsStorageTask : public Task {
public:
    OptionsStorageTask(Task *parent) : Task(parent) { }

    // TODO
    void set(/* ... */)
    {
        iq_ = createIQ(doc(), "set", "", id());

        QDomElement prvt = doc()->createElementNS("jabber:iq:private", "query");
        iq_.appendChild(prvt);

        // ...
    }

    void get()
    {
        iq_ = createIQ(doc(), "get", "", id());

        QDomElement prvt = doc()->createElementNS("jabber:iq:private", "query");
        iq_.appendChild(prvt);

        QDomElement options = doc()->createElementNS(ApplicationInfo::storageNS(), "options");
        prvt.appendChild(options);
    }

    void onGo() { send(iq_); }

    bool take(const QDomElement &x)
    {
        if (!iqVerify(x, "", id()))
            return false;

        if (x.attribute("type") == "result") {
            QDomElement q = queryTag(x);
            for (QDomNode n = q.firstChild(); !n.isNull(); n = n.nextSibling()) {
                QDomElement e = n.toElement();
                if (!e.isNull() && e.tagName() == "options" && e.namespaceURI() == ApplicationInfo::storageNS()) {
                    options_ = e;
                }
            }
            setSuccess();
        } else {
            setError(x);
        }
        return true;
    }

    const QDomElement &options() const { return options_; }

private:
    QDomElement iq_;
    QDomElement options_;
};

// ----------------------------------------------------------------------------

/**
 * Returns the singleton instance of this class
 * \return Instance of PsiOptions
 */
PsiOptions *PsiOptions::instance()
{
    if (!instance_)
        instance_ = new PsiOptions();
    return instance_;
}

/**
 * Returns the instance of this class containing default values of all options
 * \return Instance of PsiOptions
 */
const PsiOptions *PsiOptions::defaults()
{
    if (!defaults_)
        defaults_ = new PsiOptions();
    return defaults_;
}

/**
 * Reset the singleton instance of this class
 * this delete the old instance so be sure no references are there anymore
 */
void PsiOptions::reset()
{
    delete instance_;
    instance_ = nullptr;
}

/**
 * initizialises the default options for a new profile
 */
bool PsiOptions::newProfile()
{
    bool ok = true;
    if (!load(":/options/newprofile.xml")) {
        ok = false;
    }
    // Only new profiles: preserve the user's existing choice on upgrades.
    if (qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const auto families = QFontDatabase::families();
#else
        const auto families = QFontDatabase().families();
#endif
        if (families.contains(EmojiSupport::platformFamily(), Qt::CaseInsensitive))
            setOption(QStringLiteral("options.iconsets.emoticons"), QStringList {});
    }
    StatusPreset(tr("Away from desk"), tr("I am away from my desk.  Leave a message."), XMPP::Status::Away)
        .toOptions(this);
    StatusPreset(tr("Showering"), tr("I'm in the shower.  You'll have to wait for me to get out."), XMPP::Status::Away)
        .toOptions(this);
    StatusPreset(tr("Eating"), tr("Out eating.  Mmmm.. food."), XMPP::Status::Away).toOptions(this);
    StatusPreset(tr("Sleep"), tr("Sleep is good.  Zzzzz"), XMPP::Status::DND).toOptions(this);
    StatusPreset(tr("Work"), tr("Can't chat.  Gotta work."), XMPP::Status::DND).toOptions(this);
    StatusPreset(tr("Air"), tr("Stepping out to get some fresh air."), XMPP::Status::Away).toOptions(this);
    StatusPreset(tr("Movie"), tr("Out to a movie.  Is that OK with you?"), XMPP::Status::Away).toOptions(this);
    StatusPreset(tr("Secret"), tr("I'm not available right now and that's all you need to know."), XMPP::Status::XA)
        .toOptions(this);
    StatusPreset(tr("Out for the night"), tr("Out for the night."), XMPP::Status::Away).toOptions(this);
    StatusPreset(tr("Greece"), tr("I have gone to a far away place.  I will be back someday!"), XMPP::Status::XA)
        .toOptions(this);

    {
        QStringList pluginsKeys;
#ifdef PSI_PLUGINS
        PluginManager *pm      = PluginManager::instance();
        QStringList    plugins = pm->availablePlugins();
        for (const QString &plugin : std::as_const(plugins)) {
            pluginsKeys << plugin + "-plugin";
        }
#endif
        ToolbarPrefs chatToolbar;
        chatToolbar.on   = true;
        chatToolbar.name = "Chat";
        chatToolbar.keys << "chat_clear" << "chat_find" << "chat_html_text" << "chat_add_contact";
        chatToolbar.keys += pluginsKeys;
        chatToolbar.keys << "spacer" << "chat_icon" << "chat_file" << "chat_pgp" << "chat_info" << "chat_history"
                         << "chat_voice" << "chat_whiteboard" << "chat_share_files" << "chat_active_contacts"
                         << "chat_templates";

        ToolbarPrefs groupchatToolbar;
        groupchatToolbar.on   = true;
        groupchatToolbar.name = "Groupchat";
        groupchatToolbar.keys << PsiActionList::RoomProfileAction << "gchat_clear" << "gchat_find"
                              << "gchat_html_text" << "gchat_configure"
                              << "gchat_set_topic" << "gchat_templates" << "gchat_share_files";
        groupchatToolbar.keys += pluginsKeys;
        groupchatToolbar.keys << "spacer" << "gchat_encryption" << "gchat_icon";

        ToolbarPrefs buttons;
        buttons.name = tr("Buttons");
        buttons.on   = true;
        buttons.keys << "button_options" << "button_status";
        buttons.dock = Qt3Dock_Bottom;

        ToolbarPrefs showContacts;
        showContacts.on   = true;
        showContacts.name = tr("Show contacts");
        showContacts.keys = RosterToolbar::defaultActions();

        QList<ToolbarPrefs> toolbars = { chatToolbar, groupchatToolbar, buttons, showContacts };
        for (ToolbarPrefs tb : std::as_const(toolbars)) {
            tb.locked = true;
            PsiToolBar::structToOptions(this, tb);
        }
    }

    setOption("options.status.auto-away.message", tr("Auto Status (idle)"));

    return ok;
}

/**
 * Checks for existing saved Options.
 * Does not guarantee that load succeeds if the config file was corrupted.
 */
bool PsiOptions::exists(QString fileName) { return OptionsTree::exists(fileName); }

/**
 * Loads the options present in the xml config file named.
 * \param file Name of the xml config file to load
 * \return Success
 */
// Migrate each loaded layer before merging it with defaults, so explicit new
// keys win and an old profile can still override the system defaults.
static void migrateChatOptions(QDomElement root)
{
    auto ui = root.firstChildElement("options").firstChildElement("ui");
    auto chat = ui.firstChildElement("chat");
    if (chat.isNull())
        return;

    // Retire only the old bundled rule, preserving any user-supplied QSS.
    auto css = chat.firstChildElement("css");
    const auto oldRule = QStringLiteral(R"(/*Last message correction*/
QWidget#bottomFrame>QWidget>QTextEdit[correction="true"] {
      background-color: rgb(160,160,0);
})");
    auto style = css.text();
    if (style.startsWith(oldRule)) {
        style.remove(0, oldRule.size());
        while (!css.firstChild().isNull())
            css.removeChild(css.firstChild());
        css.appendChild(root.ownerDocument().createTextNode(style));
    }

    auto oldSize = chat.firstChildElement("groupchat-auto-download-size");
    auto oldPreviews = chat.firstChildElement("show-previews");
    if (oldSize.isNull() && oldPreviews.isNull())
        return;

    auto muc = ui.firstChildElement("muc");
    if (muc.isNull()) {
        muc = root.ownerDocument().createElement("muc");
        ui.appendChild(muc);
    }
    if (!oldSize.isNull()) {
        if (muc.firstChildElement("auto-download-size").isNull()) {
            oldSize.setTagName("auto-download-size");
            muc.appendChild(oldSize);
        } else {
            chat.removeChild(oldSize);
        }
    }
    if (!oldPreviews.isNull() && muc.firstChildElement("show-previews").isNull())
        muc.appendChild(oldPreviews.cloneNode(true));
}

// Chat editor shortcuts that used to ship with these exact defaults. A
// profile that still holds one of them gets the current default; any other
// binding is a deliberate user choice and is left untouched. The marker
// keeps the migration one-shot, so a binding that the user later sets back
// to a retired default is not rewritten again.
static void migrateChatShortcuts(QDomElement root)
{
    const QLatin1String migrationName("chat-edit-arrows");

    // An option file wraps the option tree in an outer <options> element,
    // while other sources hand over the tree itself.
    QDomElement options = root.firstChildElement(QLatin1String("options"));
    if (options.isNull())
        options = root;

    QDomElement migrations = options.firstChildElement(QLatin1String("shortcut-migrations"));
    if (!migrations.isNull() && migrations.firstChildElement(migrationName).text() == QLatin1String("true"))
        return;

    // Key sequences of a shortcut element, in saved order.
    const auto readKeys = [](const QDomElement &element) {
        QList<QKeySequence> keys;
        if (element.attribute(QLatin1String("type")) == QLatin1String("QVariantList")) {
            for (QDomElement item = element.firstChildElement(QLatin1String("item")); !item.isNull();
                 item = item.nextSiblingElement(QLatin1String("item"))) {
                keys << QKeySequence(item.text().trimmed());
            }
        } else {
            keys << QKeySequence(element.text().trimmed());
        }
        return keys;
    };

    // Replaces the key sequences of a shortcut element, keeping its comment.
    const auto writeKeys = [](QDomElement element, const QList<QKeySequence> &keys) {
        QDomDocument doc = element.ownerDocument();
        while (!element.firstChild().isNull())
            element.removeChild(element.firstChild());

        if (keys.size() == 1 && element.attribute(QLatin1String("type")) != QLatin1String("QVariantList")) {
            element.appendChild(doc.createTextNode(keys.first().toString(QKeySequence::PortableText)));
            return;
        }

        element.setAttribute(QLatin1String("type"), QLatin1String("QVariantList"));
        for (const QKeySequence &key : keys) {
            QDomElement item = doc.createElement(QLatin1String("item"));
            item.setAttribute(QLatin1String("type"), QLatin1String("QKeySequence"));
            item.appendChild(doc.createTextNode(key.toString(QKeySequence::PortableText)));
            element.appendChild(item);
        }
    };

    const QDomElement chat = options.firstChildElement(QLatin1String("shortcuts")).firstChildElement(QLatin1String("chat"));
    if (!chat.isNull()) {
        const int ctrl = int(Qt::ControlModifier);
        const int alt  = int(Qt::AltModifier);

        const auto migrate = [&chat, &readKeys, &writeKeys](const char *name, const QList<QKeySequence> &from,
                                                            const QList<QKeySequence> &to) {
            QDomElement element = chat.firstChildElement(QLatin1String(name));
            if (element.isNull() || readKeys(element) != from)
                return;
            writeKeys(element, to);
        };

        const QKeySequence editUp(Qt::Key_Up);
        const QKeySequence editDown(Qt::Key_Down);
        const QKeySequence ctrlUp(Qt::Key_Up | ctrl);
        const QKeySequence ctrlDown(Qt::Key_Down | ctrl);

        // Older defaults replaced by the current bindings.
        migrate("edit-last-message", { editUp }, { editUp, ctrlUp });
        migrate("edit-last-message", { editUp, ctrlUp, ctrlDown }, { editUp, ctrlUp });
        migrate("cancel-correction", { editDown }, { editDown, ctrlDown });
        migrate("show-messagePrev", { ctrlUp }, { QKeySequence(Qt::Key_Up | alt) });
        migrate("show-messageNext", { ctrlDown }, { QKeySequence(Qt::Key_Down | alt) });
    }

    // Remember that this option file went through the migration and drop
    // markers of superseded migrations.
    QDomDocument doc = options.ownerDocument();
    if (migrations.isNull()) {
        migrations = doc.createElement(QLatin1String("shortcut-migrations"));
        migrations.setAttribute(QLatin1String("comment"),
                                QLatin1String("One-time shortcut migrations already applied"));
        options.appendChild(migrations);
    }
    QDomElement stale = migrations.firstChildElement(QLatin1String("chat-edit-history"));
    while (!stale.isNull()) {
        migrations.removeChild(stale);
        stale = migrations.firstChildElement(QLatin1String("chat-edit-history"));
    }

    QDomElement marker = migrations.firstChildElement(migrationName);
    if (marker.isNull()) {
        marker = doc.createElement(migrationName);
        migrations.appendChild(marker);
    }
    marker.setAttribute(QLatin1String("type"), QLatin1String("bool"));
    while (!marker.firstChild().isNull())
        marker.removeChild(marker.firstChild());
    marker.appendChild(doc.createTextNode(QStringLiteral("true")));
}

bool PsiOptions::load(QString file)
{
    QDomDocument doc;
    if (!AtomicXmlFile(file).loadDocument(&doc))
        return false;
    auto root = doc.documentElement();
    RosterToolbar::migrateActivity(root);
    migrateChatOptions(root);
    migrateChatShortcuts(root);
    return loadOptions(root, "options", ApplicationInfo::optionsNS());
}

/**
 * Loads the options stored in the private storage of
 * the given client connection.
 * \param client the client whose private storage should be checked
 */
void PsiOptions::load(XMPP::Client *client)
{
    OptionsStorageTask *t = new OptionsStorageTask(client->rootTask());
    connect(t, SIGNAL(finished()), SLOT(getOptionsStorage_finished()));
    t->get();
    t->go(true);
}

/**
 * Saves the options tree to an xml config file.
 * \param file Name of file to save to
 * \return Success
 */
bool PsiOptions::save(QString file)
{
    return saveOptions(file, "options", ApplicationInfo::optionsNS(), ApplicationInfo::version());
}

PsiOptions::PsiOptions() : OptionsTree(), autoSaveTimer_(nullptr)
{
    autoSaveTimer_ = new QTimer(this);
    autoSaveTimer_->setSingleShot(true);
    autoSaveTimer_->setInterval(1000);
    connect(autoSaveTimer_, SIGNAL(timeout()), SLOT(saveToAutoFile()));

    setParent(QCoreApplication::instance());
    autoSave(false);

    if (!load(":/options/default.xml"))
        qWarning("ERROR: Failed to load default options");
#ifdef Q_OS_MACOS
    if (!load(":/options/macosx.xml"))
        qWarning("ERROR: Failed to load Mac OS X-specific options");
#endif
#ifdef Q_OS_WIN
    if (!load(":/options/windows.xml"))
        qWarning("ERROR: Failed to load Windows-specific options");
#endif
}

PsiOptions::~PsiOptions()
{
    // since we queue connection to saveToAutoFile, so if some option was saved prior
    // to program termination, the PsiOptions is never given the chance to save
    // the changed option
    if (!autoFile_.isEmpty()) {
        saveToAutoFile();
    }
}

/**
 * Sets whether to automatically save the options each time they change
 *
 * \param autoSave Enable/disable the feature
 * \param autoFile File to automatically save to (not needed when disabling the feature)
 */
void PsiOptions::autoSave(bool autoSave, QString autoFile)
{
    if (autoSave) {
        connect(this, SIGNAL(optionChanged(const QString &)), autoSaveTimer_, SLOT(start()));
        autoFile_ = autoFile;
    } else {
        disconnect(this, SIGNAL(optionChanged(const QString &)), autoSaveTimer_, SLOT(start()));
        autoFile = "";
    }
}

/**
 * Saves to the previously set file, if automatic saving is enabled
 */
void PsiOptions::saveToAutoFile()
{
    if (!autoFile_.isEmpty()) {
        save(autoFile_);
    }
}

/**
 * This slot is called when the stored options retrieval is finished.
 */
void PsiOptions::getOptionsStorage_finished()
{
    OptionsStorageTask *t = static_cast<OptionsStorageTask *>(sender());
    if (t->success()) {
        QDomElement e = t->options();
        e.setAttribute("xmlns", ApplicationInfo::optionsNS());
        RosterToolbar::migrateActivity(e);
        migrateChatOptions(e);
        loadOptions(e, "options", ApplicationInfo::optionsNS());
    }
}

/**
 * Reset node \a name to default value
 * \return Nothing
 */
void PsiOptions::resetOption(const QString &name)
{
    defaults(); // to init defaults_
    QStringList nodes = getChildOptionNames(name);

    if (!isInternalNode(name)) {
        const QVariant &dev = defaults_->getOption(name);
        if (!dev.isValid()) { // don't touch non exist nodes
            return;
        }
        const QVariant &prev = getOption(name);
        if (prev == dev) { // do nothing if values is identical
            return;
        }
        setOption(name, dev);
    } else { // internal node
        for (const QString &node : std::as_const(nodes)) {
            const QVariant &dev = defaults_->getOption(node);
            if (!dev.isValid()) {
                continue;
            }
            const QVariant &prev = getOption(node);
            if (prev == dev) {
                continue;
            }
            setOption(node, dev);
        }
    }
}

PsiOptions *PsiOptions::instance_ = nullptr;
PsiOptions *PsiOptions::defaults_ = nullptr;
