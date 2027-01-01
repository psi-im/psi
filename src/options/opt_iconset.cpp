#include "opt_iconset.h"

#include "applicationinfo.h"
#include "iconwidget.h"
#include "psicon.h"
#include "psiiconset.h"
#include "psioptions.h"
#include "ui_opt_iconset_activity.h"
#include "ui_opt_iconset_affiliation.h"
#include "ui_opt_iconset_client.h"
#include "ui_opt_iconset_emo.h"
#include "ui_opt_iconset_mood.h"
#include "ui_opt_iconset_roster.h"
#include "ui_opt_iconset_system.h"
#include "ui_ui_isdetails.h"

#include <QApplication>
#include <QCursor>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFont>
#include <QMutex>
#include <QPalette>
#include <QStandardPaths>
#include <QTabWidget>
#include <QThread>
#include <QTreeWidget>

#include <optional>

class IconsetEmoUI : public QWidget, public Ui::IconsetEmo {
public:
    IconsetEmoUI() : QWidget() { setupUi(this); }
};

class IconsetMoodUI : public QWidget, public Ui::IconsetMood {
public:
    IconsetMoodUI() : QWidget() { setupUi(this); }
};

class IconsetClientUI : public QWidget, public Ui::IconsetClient {
public:
    IconsetClientUI() : QWidget() { setupUi(this); }
};

class IconsetActivityUI : public QWidget, public Ui::IconsetActivity {
public:
    IconsetActivityUI() : QWidget() { setupUi(this); }
};

class IconsetSystemUI : public QWidget, public Ui::IconsetSystem {
public:
    IconsetSystemUI() : QWidget() { setupUi(this); }
};

class IconsetAffiliationUI : public QWidget, public Ui::IconsetAffiliation {
public:
    IconsetAffiliationUI() : QWidget() { setupUi(this); }
};

class IconsetRosterUI : public QWidget, public Ui::IconsetRoster {
public:
    IconsetRosterUI() : QWidget() { setupUi(this); }
};

class IconsetDetailsDlg : public QDialog, public Ui::IconsetDetailsDlg {
public:
    IconsetDetailsDlg(PsiCon *psicon, QWidget *parent, const char *name, bool modal) : QDialog(parent), psi(psicon)
    {
        setAttribute(Qt::WA_DeleteOnClose);
        setupUi(this);

        psi->dialogRegister(this);

        QStringList bold_labels({ "lb_name2", "lb_version2", "lb_date2", "lb_home2", "lb_desc2", "lb_authors" });

        QList<QLabel *> labels = findChildren<QLabel *>();
        for (QLabel *l : std::as_const(labels)) {
            if (bold_labels.contains(l->objectName())) {
                QFont font = l->font();
                font.setBold(true);
                l->setFont(font);
            }
        }

        setObjectName(name);
        setModal(modal);
    }

    ~IconsetDetailsDlg() { psi->dialogUnregister(this); }

    void setIconset(const Iconset &is)
    {
        setWindowTitle(windowTitle().arg(is.name()));

        lb_name->setText(is.name());
        lb_version->setText(is.version());

        if (is.description().isEmpty()) {
            lb_desc->hide();
            lb_desc2->hide();
        } else
            lb_desc->setText(is.description());

        if (!is.homeUrl().isEmpty()) {
            lb_home->setTitle(is.homeUrl());
            lb_home->setUrl(is.homeUrl());
        } else {
            lb_home->hide();
            lb_home2->hide();
        }

        if (is.creation().isEmpty()) {
            lb_date->hide();
            lb_date2->hide();
        } else {
            QDate date = QDate::fromString(is.creation(), Qt::ISODate);
            lb_date->setText(QLocale().toString(date, QLocale::ShortFormat));
        }

        if (is.authors().count() == 0) {
            ptv_authors->hide();
            lb_authors->hide();
        } else {
            QString    authors;
            const auto aList = is.authors();
            for (const auto &it : aList) {
                if (!authors.isEmpty())
                    authors += "<br><br>";
                authors += it;
            }
            ptv_authors->setText("<qt><nobr>" + authors + "</nobr></qt>");
        }

        isd_iconset->setIconset(is);

        resize(sizeHint());
    }

private:
    PsiCon *psi;
};

static void isDetails(const Iconset &is, QWidget *parent, PsiCon *psi)
{
    IconsetDetailsDlg *isd = new IconsetDetailsDlg(psi, parent, "IconsetDetailsDlg", false);
    isd->setIconset(is);
    isd->show();
}

static int countIconsets(QString addDir, QStringList excludeList)
{
    int count = 0;

    const auto &dirs = ApplicationInfo::dataDirs();
    for (const QString &dataDir : dirs) {
        QDir dir(dataDir + "/iconsets" + addDir);

        const auto &fiList = dir.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries);
        for (const QFileInfo &fi : fiList) {
            QString iconsetId = fi.absoluteFilePath().section('/', -2);
            if (excludeList.contains(iconsetId) || !Iconset::isSourceAllowed(fi))
                continue;

            count++;
            excludeList << iconsetId;
        }
    }

    return count;
}

static int countKdeEmoticonsIconsets(QStringList excludeList)
{
    int count = 0;

    const auto &dirs = QStandardPaths::locateAll(QStandardPaths::GenericDataLocation, QLatin1String("emoticons"),
                                                 QStandardPaths::LocateDirectory);
    for (const QString &d : dirs) {
        QDir        dir(d);
        const auto &fiList = dir.entryInfoList(QDir::NoDotAndDotDot | QDir::AllDirs);
        for (const QFileInfo &fi : fiList) {
            QString iconsetId = fi.fileName();
            if (excludeList.contains(iconsetId))
                continue;
            count++;
            excludeList << iconsetId;
        }
    }

    return count;
}

//----------------------------------------------------------------------------
// IconsetLoadEvent
//----------------------------------------------------------------------------

class IconsetLoadEvent : public QEvent {
public:
    IconsetLoadEvent(IconsetLoadThread *par, std::optional<Iconset> i = {}) :
        QEvent(QEvent::User), p(par), is(std::move(i))
    {
    }

    IconsetLoadThread *thread() const { return p; }

    // if iconset() is '0' then it means that iconset wasn't loaded successfully
    std::optional<Iconset> iconset() const { return is; }

private:
    IconsetLoadThread     *p;
    std::optional<Iconset> is;
};

//----------------------------------------------------------------------------
// IconsetFinishEvent
//----------------------------------------------------------------------------

class IconsetFinishEvent : public QEvent {
public:
    IconsetFinishEvent() : QEvent(static_cast<QEvent::Type>(QEvent::User + 1)) { }
};

//----------------------------------------------------------------------------
// IconsetLoadThreadDestroyEvent
//----------------------------------------------------------------------------

class IconsetLoadThreadDestroyEvent : public QEvent {
public:
    IconsetLoadThreadDestroyEvent(QThread *t) : QEvent(static_cast<QEvent::Type>(QEvent::User + 2)), thread(t) { }

    ~IconsetLoadThreadDestroyEvent()
    {
        thread->wait();
        delete thread;
    }

private:
    QThread *thread;
};

//----------------------------------------------------------------------------
// IconsetLoadThread
//----------------------------------------------------------------------------

class IconsetLoadThread : public QThread {
public:
    IconsetLoadThread(QObject *parent, QString addPath);
    void        excludeIconsets(QStringList);
    inline void probeKdeEmoticons(bool probe) { kdeEmoticons = probe; }

    bool cancelled;

protected:
    void run();
    void loadPsiIconsets();
    void loadKdeEmoticons();
    void postEvent(QEvent *);

private:
    QObject    *parent;
    QString     addPath;
    QStringList failedList;
    QStringList excludeList;
    bool        kdeEmoticons = false;
};

IconsetLoadThread::IconsetLoadThread(QObject *p, QString path) : cancelled(false), parent(p), addPath(path) { }

void IconsetLoadThread::excludeIconsets(QStringList l) { excludeList += l; }

static QMutex threadCancelled, threadMutex;

void IconsetLoadThread::postEvent(QEvent *e)
{
    threadCancelled.lock();
    bool cancel = cancelled;
    threadCancelled.unlock();

    if (cancel) {
        delete e;
        return;
    }

    QApplication::postEvent(parent, e);
}

void IconsetLoadThread::run()
{
    loadPsiIconsets();
    if (kdeEmoticons)
        loadKdeEmoticons();

    for (int i = 0; i < failedList.size(); i++) {
        postEvent(new IconsetLoadEvent(this));
    }

    postEvent(new IconsetFinishEvent());
    QApplication::postEvent(qApp, new IconsetLoadThreadDestroyEvent(this)); // self destruct
}

void IconsetLoadThread::loadKdeEmoticons()
{
    QStringList failedList;
    const auto &dirs = QStandardPaths::locateAll(QStandardPaths::GenericDataLocation, QLatin1String("emoticons"),
                                                 QStandardPaths::LocateDirectory);
    for (const QString &d : dirs) {
        QDir        dir(d);
        const auto &fiList = dir.entryInfoList(QDir::NoDotAndDotDot | QDir::AllDirs);
        for (const QFileInfo &fi : fiList) {

            threadCancelled.lock();
            bool cancel = cancelled;
            threadCancelled.unlock();

            if (cancel)
                return;

            QString iconsetId = fi.fileName();
            if (excludeList.contains(iconsetId) || !Iconset::isSourceAllowed(fi))
                continue;

            Iconset is;

            if (is.load(fi.absoluteFilePath(), Iconset::Format::KdeEmoticons)) {
                failedList.removeOne(is.id());
                excludeList << is.id();

                // don't forget to delete iconset in ::event()!
                postEvent(new IconsetLoadEvent(this, is));
            } else {
                failedList << iconsetId;
            }
        }
    }
}

void IconsetLoadThread::loadPsiIconsets()
{
    threadMutex.lock();
    QStringList dirs = ApplicationInfo::dataDirs();
    threadMutex.unlock();

    for (const QString &dataDir : std::as_const(dirs)) {
        QDir       dir(dataDir + "/iconsets" + addPath);
        const auto icsFiList = dir.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries);
        for (const QFileInfo &iconsetFI : icsFiList) {
            if (!Iconset::isSourceAllowed(iconsetFI))
                continue;

            threadCancelled.lock();
            bool cancel = cancelled;
            threadCancelled.unlock();

            if (cancel)
                return;

            QString iconsetId = iconsetFI.absoluteFilePath().section('/', -2);
            if (excludeList.contains(iconsetId))
                continue;

            Iconset is;

            if (is.load(iconsetFI.absoluteFilePath())) {
                failedList.removeOne(is.id());
                excludeList << is.id();

                // don't forget to delete iconset in ::event()!
                postEvent(new IconsetLoadEvent(this, is));
            } else {
                failedList << iconsetId;
            }
        }
    }
}

//----------------------------------------------------------------------------
// OptionsTabIconsetSystem
//----------------------------------------------------------------------------

OptionsTabIconsetSystem::OptionsTabIconsetSystem(QObject *parent) :
    OptionsTab(parent, "iconset_system", "", tr("System Icons"), tr("Select the system iconset")), w(nullptr),
    thread(nullptr)
{
}

OptionsTabIconsetSystem::~OptionsTabIconsetSystem() { cancelThread(); }

QWidget *OptionsTabIconsetSystem::widget()
{
    if (w)
        return nullptr;

    w                  = new IconsetSystemUI;
    IconsetSystemUI *d = static_cast<IconsetSystemUI *>(w);

    connect(d->pb_sysDetails, SIGNAL(clicked()), SLOT(previewIconset()));

    // TODO: add ToolTip

    return w;
}

void OptionsTabIconsetSystem::applyOptions()
{
    if (!w || thread)
        return;

    IconsetSystemUI *d  = static_cast<IconsetSystemUI *>(w);
    Iconset          is = d->iss_system->iconset();
    if (is.count() > 0) {
        QFileInfo fi(is.fileName());
        PsiOptions::instance()->setOption("options.iconsets.system", fi.fileName());
    }
}

void OptionsTabIconsetSystem::restoreOptions()
{
    if (!w || thread)
        return;

    IconsetSystemUI *d = static_cast<IconsetSystemUI *>(w);
    d->iss_system->clear();
    QStringList loaded;

    d->setCursor(Qt::WaitCursor);

    d->iss_system->setEnabled(false);
    d->pb_sysDetails->setEnabled(false);

    d->progress->show();
    d->progress->setValue(0);

    numIconsets    = countIconsets("/system", loaded);
    iconsetsLoaded = 0;

    cancelThread();

    thread = new IconsetLoadThread(this, "/system");
    thread->start();
}

bool OptionsTabIconsetSystem::event(QEvent *e)
{
    IconsetSystemUI *d = static_cast<IconsetSystemUI *>(w);
    if (e->type() == QEvent::User) { // iconset load event
        IconsetLoadEvent *le = static_cast<IconsetLoadEvent *>(e);

        if (thread != le->thread())
            return false;

        if (!numIconsets)
            numIconsets = 1;
        d->progress->setValue(int((float(100 * ++iconsetsLoaded / numIconsets))));

        auto iopt = le->iconset();
        if (iopt) {
            PsiIconset::instance()->stripFirstAnimFrame(*iopt);
            d->iss_system->insert(*iopt);

            QFileInfo fi(iopt->fileName());
            if (fi.fileName() == PsiOptions::instance()->getOption("options.iconsets.system").toString())
                d->iss_system->lastItem()->setSelected(true);
        }

        return true;
    } else if (e->type() == QEvent::User + 1) { // finish event
        d->iss_system->setEnabled(true);
        d->pb_sysDetails->setEnabled(true);

        connect(d->iss_system, SIGNAL(currentItemChanged(QListWidgetItem *, QListWidgetItem *)), SIGNAL(dataChanged()));

        d->progress->hide();

        d->unsetCursor();
        thread = nullptr;

        return true;
    }

    return false;
}

void OptionsTabIconsetSystem::previewIconset()
{
    IconsetSystemUI *d  = static_cast<IconsetSystemUI *>(w);
    Iconset          is = d->iss_system->iconset();
    if (is.count() > 0) {
        isDetails(is, parentWidget->parentWidget(), psi);
    }
}

void OptionsTabIconsetSystem::setData(PsiCon *psicon, QWidget *p)
{
    psi          = psicon;
    parentWidget = p;
}

void OptionsTabIconsetSystem::cancelThread()
{
    if (thread) {
        threadCancelled.lock();
        thread->cancelled = true;
        threadCancelled.unlock();

        thread = nullptr;
    }
}

//----------------------------------------------------------------------------
// OptionsTabIconsetEmoticons
//----------------------------------------------------------------------------

OptionsTabIconsetEmoticons::OptionsTabIconsetEmoticons(QObject *parent) :
    OptionsTab(parent, "iconset_emoticons", "", tr("Emoticons"), tr("Select your emoticon iconsets")), w(nullptr),
    thread(nullptr)
{
}

OptionsTabIconsetEmoticons::~OptionsTabIconsetEmoticons() { cancelThread(); }

QWidget *OptionsTabIconsetEmoticons::widget()
{
    if (w)
        return nullptr;

    w               = new IconsetEmoUI;
    IconsetEmoUI *d = static_cast<IconsetEmoUI *>(w);

    connect(d->pb_emoUp, SIGNAL(clicked()), d->iss_emoticons, SLOT(moveItemUp()));
    connect(d->pb_emoUp, SIGNAL(clicked()), SIGNAL(dataChanged()));
    connect(d->pb_emoDown, SIGNAL(clicked()), d->iss_emoticons, SLOT(moveItemDown()));
    connect(d->pb_emoDown, SIGNAL(clicked()), SIGNAL(dataChanged()));
    connect(d->pb_emoDetails, SIGNAL(clicked()), SLOT(previewIconset()));

    d->ck_useEmoticons->setToolTip(
        tr("<P>Emoticons are short sequences of characters that are used to convey an emotion or idea.</P>"
           "<P>Enable this option to convert typed smileys to emoji and show graphical emoticons in messages.</P>"
           "<P>For example, <B>:-)</B> would be replaced by <icon name=\"psi/smile\"></P>"));

    // TODO: add ToolTip

    return w;
}

void OptionsTabIconsetEmoticons::applyOptions()
{
    if (!w || thread)
        return;

    IconsetEmoUI *d = static_cast<IconsetEmoUI *>(w);
    PsiOptions::instance()->setOption("options.ui.emoticons.use-emoticons", d->ck_useEmoticons->isChecked());

    QStringList list;
    for (int row = 0; row < d->iss_emoticons->count(); row++) {
        IconWidgetItem *item = static_cast<IconWidgetItem *>(d->iss_emoticons->item(row));

        if (item->isSelected()) {
            auto is = item->iconset();
            if (is.count() > 0) {
                QFileInfo fi(is.fileName());
                list << fi.fileName();
            }
        }
    }
    PsiOptions::instance()->setOption("options.iconsets.emoticons", list);
}

void OptionsTabIconsetEmoticons::restoreOptions()
{
    if (!w || thread)
        return;

    IconsetEmoUI *d = static_cast<IconsetEmoUI *>(w);
    d->ck_useEmoticons->setChecked(PsiOptions::instance()->getOption("options.ui.emoticons.use-emoticons").toBool());

    // fill in the iconset view
    d->iss_emoticons->clear();

    {
        for (const Iconset &is : std::as_const(PsiIconset::instance()->emoticons)) {
            d->iss_emoticons->insert(is);
            d->iss_emoticons->lastItem()->setSelected(true);
        }
    }

    {
        QStringList loaded;
        {
            for (const Iconset &tmp : std::as_const(PsiIconset::instance()->emoticons)) {
                loaded << tmp.id();
            }
        }

        d->setCursor(Qt::WaitCursor);

        d->ck_useEmoticons->setEnabled(false);
        d->groupBox9->setEnabled(false);

        d->progress->show();
        d->progress->setValue(0);

        numIconsets    = countIconsets("/emoticons", loaded) + countKdeEmoticonsIconsets(loaded);
        iconsetsLoaded = 0;

        cancelThread();

        thread = new IconsetLoadThread(this, "/emoticons");
        thread->excludeIconsets(loaded);
        thread->probeKdeEmoticons(true);
        thread->start();
    }
}

bool OptionsTabIconsetEmoticons::event(QEvent *e)
{
    IconsetEmoUI *d = static_cast<IconsetEmoUI *>(w);
    if (e->type() == QEvent::User) { // iconset load event
        IconsetLoadEvent *le = static_cast<IconsetLoadEvent *>(e);

        if (thread != le->thread())
            return false;

        if (!numIconsets)
            numIconsets = 1;
        d->progress->setValue(int(float(100 * ++iconsetsLoaded / numIconsets)));

        auto isopt = le->iconset();
        if (isopt) {
            PsiIconset::removeAnimation(*isopt);
            d->iss_emoticons->insert(*isopt);
        }

        return true;
    } else if (e->type() == QEvent::User + 1) { // finish event
        d->ck_useEmoticons->setEnabled(true);
        d->groupBox9->setEnabled(true);

        connect(d->iss_emoticons, SIGNAL(currentItemChanged(QListWidgetItem *, QListWidgetItem *)),
                SIGNAL(dataChanged()));

        bool checked = d->ck_useEmoticons->isChecked();
        d->ck_useEmoticons->setChecked(true);
        d->ck_useEmoticons->setChecked(checked);

        d->progress->hide();

        d->unsetCursor();
        thread = nullptr;

        return true;
    }

    return false;
}

void OptionsTabIconsetEmoticons::previewIconset()
{
    IconsetEmoUI *d  = static_cast<IconsetEmoUI *>(w);
    Iconset       is = d->iss_emoticons->iconset();
    if (is.count() > 0) {
        isDetails(is, parentWidget->parentWidget(), psi);
    }
}

void OptionsTabIconsetEmoticons::setData(PsiCon *psicon, QWidget *p)
{
    psi          = psicon;
    parentWidget = p;
}

void OptionsTabIconsetEmoticons::cancelThread()
{
    if (thread) {
        threadCancelled.lock();
        thread->cancelled = true;
        threadCancelled.unlock();

        thread = nullptr;
    }
}

//----------------------------------------------------------------------------
// OptionsTabIconsetMoods
//----------------------------------------------------------------------------

OptionsTabIconsetMoods::OptionsTabIconsetMoods(QObject *parent) :
    OptionsTab(parent, "iconset_moods", "", tr("Moods"), tr("Select your mood iconset")), w(nullptr), thread(nullptr)
{
}

OptionsTabIconsetMoods::~OptionsTabIconsetMoods() { cancelThread(); }

QWidget *OptionsTabIconsetMoods::widget()
{
    if (w)
        return nullptr;

    w                = new IconsetMoodUI;
    IconsetMoodUI *d = static_cast<IconsetMoodUI *>(w);

    connect(d->pb_moodDetails, SIGNAL(clicked()), SLOT(previewIconset()));

    return w;
}

void OptionsTabIconsetMoods::applyOptions()
{
    if (!w || thread)
        return;

    IconsetMoodUI *d = static_cast<IconsetMoodUI *>(w);

    Iconset is = d->iss_moods->iconset();
    if (is.count() > 0) {
        QFileInfo fi(is.fileName());
        PsiOptions::instance()->setOption("options.iconsets.moods", fi.fileName());
    }
}

void OptionsTabIconsetMoods::restoreOptions()
{
    if (!w || thread)
        return;

    IconsetMoodUI *d = static_cast<IconsetMoodUI *>(w);

    d->iss_moods->clear();
    QStringList loaded;

    d->setCursor(Qt::WaitCursor);

    QPalette customPal = d->palette();
    customPal.setCurrentColorGroup(QPalette::Inactive);
    d->iss_moods->setEnabled(false);
    d->iss_moods->setPalette(customPal);

    d->pb_moodDetails->setEnabled(false);
    d->pb_moodDetails->setPalette(customPal);

    d->progress->show();
    d->progress->setValue(0);

    numIconsets    = countIconsets("/moods", loaded);
    iconsetsLoaded = 0;

    cancelThread();

    thread = new IconsetLoadThread(this, "/moods");
    thread->start();
}

bool OptionsTabIconsetMoods::event(QEvent *e)
{
    IconsetMoodUI *d = static_cast<IconsetMoodUI *>(w);
    if (e->type() == QEvent::User) { // iconset load event
        IconsetLoadEvent *le = static_cast<IconsetLoadEvent *>(e);

        if (thread != le->thread())
            return false;

        if (!numIconsets)
            numIconsets = 1;
        d->progress->setValue(int(float(100 * ++iconsetsLoaded / numIconsets)));

        auto i = le->iconset();
        if (i) {
            PsiIconset::instance()->stripFirstAnimFrame(*i);
            d->iss_moods->insert(*i);

            QFileInfo fi(i->fileName());
            if (fi.fileName() == PsiOptions::instance()->getOption("options.iconsets.moods").toString())
                d->iss_moods->lastItem()->setSelected(true);
        }

        return true;
    } else if (e->type() == QEvent::User + 1) { // finish event
        d->iss_moods->setEnabled(true);
        d->iss_moods->setPalette(QPalette());

        d->pb_moodDetails->setEnabled(true);
        d->pb_moodDetails->setPalette(QPalette());

        connect(d->iss_moods, SIGNAL(currentItemChanged(QListWidgetItem *, QListWidgetItem *)), SIGNAL(dataChanged()));

        d->progress->hide();

        d->unsetCursor();
        thread = nullptr;

        return true;
    }

    return false;
}

void OptionsTabIconsetMoods::previewIconset()
{
    IconsetMoodUI *d  = static_cast<IconsetMoodUI *>(w);
    const Iconset  is = d->iss_moods->iconset();
    if (is.count() > 0) {
        isDetails(is, parentWidget->parentWidget(), psi);
    }
}

void OptionsTabIconsetMoods::setData(PsiCon *psicon, QWidget *p)
{
    psi          = psicon;
    parentWidget = p;
}

void OptionsTabIconsetMoods::cancelThread()
{
    if (thread) {
        threadCancelled.lock();
        thread->cancelled = true;
        threadCancelled.unlock();

        thread = nullptr;
    }
}
//----------------------------------------------------------------------------
// OptionsTabIconsetActivity
//----------------------------------------------------------------------------

OptionsTabIconsetActivity::OptionsTabIconsetActivity(QObject *parent) :
    OptionsTab(parent, "iconset_activities", "", tr("Activity"), tr("Select your activity iconset")), w(nullptr),
    thread(nullptr)
{
}

OptionsTabIconsetActivity::~OptionsTabIconsetActivity() { cancelThread(); }

QWidget *OptionsTabIconsetActivity::widget()
{
    if (w)
        return nullptr;

    w                    = new IconsetActivityUI;
    IconsetActivityUI *d = static_cast<IconsetActivityUI *>(w);

    connect(d->pb_activityDetails, SIGNAL(clicked()), SLOT(previewIconset()));

    return w;
}

void OptionsTabIconsetActivity::applyOptions()
{
    if (!w || thread)
        return;

    IconsetActivityUI *d = static_cast<IconsetActivityUI *>(w);

    const Iconset is = d->iss_activity->iconset();
    if (!is.isEmpty()) {
        QFileInfo fi(is.fileName());
        PsiOptions::instance()->setOption("options.iconsets.activities", fi.fileName());
    }
}

void OptionsTabIconsetActivity::restoreOptions()
{
    if (!w || thread)
        return;

    IconsetActivityUI *d = static_cast<IconsetActivityUI *>(w);

    d->iss_activity->clear();
    QStringList loaded;

    d->setCursor(Qt::WaitCursor);

    QPalette customPal = d->palette();
    customPal.setCurrentColorGroup(QPalette::Inactive);
    d->iss_activity->setEnabled(false);
    d->iss_activity->setPalette(customPal);

    d->pb_activityDetails->setEnabled(false);
    d->pb_activityDetails->setPalette(customPal);

    d->progress->show();
    d->progress->setValue(0);

    numIconsets    = countIconsets("/activities", loaded);
    iconsetsLoaded = 0;

    cancelThread();

    thread = new IconsetLoadThread(this, "/activities");
    thread->start();
}

bool OptionsTabIconsetActivity::event(QEvent *e)
{
    IconsetActivityUI *d = static_cast<IconsetActivityUI *>(w);
    if (e->type() == QEvent::User) { // iconset load event
        IconsetLoadEvent *le = static_cast<IconsetLoadEvent *>(e);

        if (thread != le->thread())
            return false;

        if (!numIconsets)
            numIconsets = 1;
        d->progress->setValue(int(float(100 * ++iconsetsLoaded / numIconsets)));

        auto i = le->iconset();
        if (i) {
            PsiIconset::instance()->stripFirstAnimFrame(*i);
            d->iss_activity->insert(*i);

            QFileInfo fi(i->fileName());
            if (fi.fileName() == PsiOptions::instance()->getOption("options.iconsets.activities").toString())
                d->iss_activity->lastItem()->setSelected(true);
        }

        return true;
    } else if (e->type() == QEvent::User + 1) { // finish event
        d->iss_activity->setEnabled(true);
        d->iss_activity->setPalette(QPalette());

        d->pb_activityDetails->setEnabled(true);
        d->pb_activityDetails->setPalette(QPalette());

        connect(d->iss_activity, SIGNAL(currentItemChanged(QListWidgetItem *, QListWidgetItem *)),
                SIGNAL(dataChanged()));

        d->progress->hide();

        d->unsetCursor();
        thread = nullptr;

        return true;
    }

    return false;
}

void OptionsTabIconsetActivity::previewIconset()
{
    IconsetActivityUI *d  = static_cast<IconsetActivityUI *>(w);
    const Iconset      is = d->iss_activity->iconset();
    if (!is.isEmpty()) {
        isDetails(is, parentWidget->parentWidget(), psi);
    }
}

void OptionsTabIconsetActivity::setData(PsiCon *psicon, QWidget *p)
{
    psi          = psicon;
    parentWidget = p;
}

void OptionsTabIconsetActivity::cancelThread()
{
    if (thread) {
        threadCancelled.lock();
        thread->cancelled = true;
        threadCancelled.unlock();

        thread = nullptr;
    }
}
//----------------------------------------------------------------------------
// OptionsTabIconsetAffiliations
//----------------------------------------------------------------------------

OptionsTabIconsetAffiliations::OptionsTabIconsetAffiliations(QObject *parent) :
    OptionsTab(parent, "iconset_affiliations", "", tr("Affiliations"), tr("Select your affiliations iconset")),
    w(nullptr), thread(nullptr)
{
}

OptionsTabIconsetAffiliations::~OptionsTabIconsetAffiliations() { cancelThread(); }

QWidget *OptionsTabIconsetAffiliations::widget()
{
    if (w)
        return nullptr;

    w                       = new IconsetAffiliationUI;
    IconsetAffiliationUI *d = static_cast<IconsetAffiliationUI *>(w);

    connect(d->pb_affiliationDetails, SIGNAL(clicked()), SLOT(previewIconset()));

    return w;
}

void OptionsTabIconsetAffiliations::applyOptions()
{
    if (!w || thread)
        return;

    IconsetAffiliationUI *d = static_cast<IconsetAffiliationUI *>(w);

    const Iconset is = d->iss_affiliation->iconset();
    if (!is.isEmpty()) {
        QFileInfo fi(is.fileName());
        PsiOptions::instance()->setOption("options.iconsets.affiliations", fi.fileName());
    }
}

void OptionsTabIconsetAffiliations::restoreOptions()
{
    if (!w || thread)
        return;

    IconsetAffiliationUI *d = static_cast<IconsetAffiliationUI *>(w);

    d->iss_affiliation->clear();
    QStringList loaded;

    d->setCursor(Qt::WaitCursor);

    QPalette customPal = d->palette();
    customPal.setCurrentColorGroup(QPalette::Inactive);
    d->iss_affiliation->setEnabled(false);
    d->iss_affiliation->setPalette(customPal);

    d->pb_affiliationDetails->setEnabled(false);
    d->pb_affiliationDetails->setPalette(customPal);

    d->progress->show();
    d->progress->setValue(0);

    numIconsets    = countIconsets("/affiliations", loaded);
    iconsetsLoaded = 0;

    cancelThread();

    thread = new IconsetLoadThread(this, "/affiliations");
    thread->start();
}

bool OptionsTabIconsetAffiliations::event(QEvent *e)
{
    IconsetAffiliationUI *d = static_cast<IconsetAffiliationUI *>(w);
    if (e->type() == QEvent::User) { // iconset load event
        IconsetLoadEvent *le = static_cast<IconsetLoadEvent *>(e);

        if (thread != le->thread())
            return false;

        if (!numIconsets)
            numIconsets = 1;
        d->progress->setValue(int(float(100 * ++iconsetsLoaded / numIconsets)));

        auto i = le->iconset();
        if (i) {
            PsiIconset::instance()->stripFirstAnimFrame(*i);
            d->iss_affiliation->insert(*i);

            QFileInfo fi(i->fileName());
            if (fi.fileName() == PsiOptions::instance()->getOption("options.iconsets.affiliations").toString())
                d->iss_affiliation->lastItem()->setSelected(true);
        }

        return true;
    } else if (e->type() == QEvent::User + 1) { // finish event
        d->iss_affiliation->setEnabled(true);
        d->iss_affiliation->setPalette(QPalette());

        d->pb_affiliationDetails->setEnabled(true);
        d->pb_affiliationDetails->setPalette(QPalette());

        connect(d->iss_affiliation, SIGNAL(currentItemChanged(QListWidgetItem *, QListWidgetItem *)),
                SIGNAL(dataChanged()));

        d->progress->hide();

        d->unsetCursor();
        thread = nullptr;

        return true;
    }

    return false;
}

void OptionsTabIconsetAffiliations::previewIconset()
{
    IconsetAffiliationUI *d  = static_cast<IconsetAffiliationUI *>(w);
    const Iconset         is = d->iss_affiliation->iconset();
    if (!is.isEmpty()) {
        isDetails(is, parentWidget->parentWidget(), psi);
    }
}

void OptionsTabIconsetAffiliations::setData(PsiCon *psicon, QWidget *p)
{
    psi          = psicon;
    parentWidget = p;
}

void OptionsTabIconsetAffiliations::cancelThread()
{
    if (thread) {
        threadCancelled.lock();
        thread->cancelled = true;
        threadCancelled.unlock();

        thread = nullptr;
    }
}

//----------------------------------------------------------------------------
// OptionsTabIconsetClients
//----------------------------------------------------------------------------

OptionsTabIconsetClients::OptionsTabIconsetClients(QObject *parent) :
    OptionsTab(parent, "iconset_clients", "", tr("Clients"), tr("Select your clients iconset")), w(nullptr),
    thread(nullptr)
{
}

OptionsTabIconsetClients::~OptionsTabIconsetClients() { cancelThread(); }

QWidget *OptionsTabIconsetClients::widget()
{
    if (w)
        return nullptr;

    w                  = new IconsetClientUI;
    IconsetClientUI *d = static_cast<IconsetClientUI *>(w);

    connect(d->pb_clientDetails, SIGNAL(clicked()), SLOT(previewIconset()));

    return w;
}

void OptionsTabIconsetClients::applyOptions()
{
    if (!w || thread)
        return;

    IconsetClientUI *d = static_cast<IconsetClientUI *>(w);

    const Iconset is = d->iss_clients->iconset();
    if (!is.isEmpty()) {
        QFileInfo fi(is.fileName());
        PsiOptions::instance()->setOption("options.iconsets.clients", fi.fileName());
    }
}

void OptionsTabIconsetClients::restoreOptions()
{
    if (!w || thread)
        return;

    IconsetClientUI *d = static_cast<IconsetClientUI *>(w);

    d->iss_clients->clear();
    QStringList loaded;

    d->setCursor(Qt::WaitCursor);

    QPalette customPal = d->palette();
    customPal.setCurrentColorGroup(QPalette::Inactive);
    d->iss_clients->setEnabled(false);
    d->iss_clients->setPalette(customPal);

    d->pb_clientDetails->setEnabled(false);
    d->pb_clientDetails->setPalette(customPal);

    d->progress->show();
    d->progress->setValue(0);

    numIconsets    = countIconsets("/clients", loaded);
    iconsetsLoaded = 0;

    cancelThread();

    thread = new IconsetLoadThread(this, "/clients");
    thread->start();
}

bool OptionsTabIconsetClients::event(QEvent *e)
{
    IconsetClientUI *d = static_cast<IconsetClientUI *>(w);
    if (e->type() == QEvent::User) { // iconset load event
        IconsetLoadEvent *le = static_cast<IconsetLoadEvent *>(e);

        if (thread != le->thread())
            return false;

        if (!numIconsets)
            numIconsets = 1;
        d->progress->setValue(int(float(100 * ++iconsetsLoaded / numIconsets)));

        auto i = le->iconset();
        if (i) {
            PsiIconset::instance()->stripFirstAnimFrame(*i);
            d->iss_clients->insert(*i);

            QFileInfo fi(i->fileName());
            if (fi.fileName() == PsiOptions::instance()->getOption("options.iconsets.clients").toString())
                d->iss_clients->lastItem()->setSelected(true);
        }

        return true;
    } else if (e->type() == QEvent::User + 1) { // finish event
        d->iss_clients->setEnabled(true);
        d->iss_clients->setPalette(QPalette());

        d->pb_clientDetails->setEnabled(true);
        d->pb_clientDetails->setPalette(QPalette());

        connect(d->iss_clients, SIGNAL(currentItemChanged(QListWidgetItem *, QListWidgetItem *)),
                SIGNAL(dataChanged()));

        d->progress->hide();

        d->unsetCursor();
        thread = nullptr;

        return true;
    }

    return false;
}

void OptionsTabIconsetClients::previewIconset()
{
    IconsetClientUI *d  = static_cast<IconsetClientUI *>(w);
    const Iconset    is = d->iss_clients->iconset();
    if (!is.isEmpty()) {
        isDetails(is, parentWidget->parentWidget(), psi);
    }
}

void OptionsTabIconsetClients::setData(PsiCon *psicon, QWidget *p)
{
    psi          = psicon;
    parentWidget = p;
}

void OptionsTabIconsetClients::cancelThread()
{
    if (thread) {
        threadCancelled.lock();
        thread->cancelled = true;
        threadCancelled.unlock();

        thread = nullptr;
    }
}

//----------------------------------------------------------------------------
// OptionsTabIconsetRoster
//----------------------------------------------------------------------------

OptionsTabIconsetRoster::OptionsTabIconsetRoster(QObject *parent) :
    OptionsTab(parent, "iconset_roster", "", tr("Roster Icons"), tr("Select iconsets for your roster")), w(nullptr),
    thread(nullptr)
{
}

OptionsTabIconsetRoster::~OptionsTabIconsetRoster() { cancelThread(); }

void OptionsTabIconsetRoster::addService(const QString &id, const QString &name)
{
    IconsetRosterUI *d    = static_cast<IconsetRosterUI *>(w);
    QTreeWidgetItem *item = new QTreeWidgetItem(d->tw_isServices, QStringList(QString(name)));
    item->setData(0, ServiceRole, QVariant(QString(id)));
    d->tw_isServices->addTopLevelItem(item);
}

QWidget *OptionsTabIconsetRoster::widget()
{
    if (w)
        return nullptr;

    w                  = new IconsetRosterUI;
    IconsetRosterUI *d = static_cast<IconsetRosterUI *>(w);

    // Initialize transport iconsets
    addService("muc", "Chat (MUC)");
    addService("gadugadu", "Gadu-Gadu");
    addService("telegram", "Telegram");
    addService("irc", "IRC");
    addService("xmpp", "XMPP");
    addService("disk", "Jabber Disk");
    addService("rss", "RSS");
    addService("sms", "SMS");
    addService("smtp", "SMTP");
    addService("transport", tr("Transport"));
    addService("vkontakte", "VKontakte");
    addService("weather", tr("Weather"));

    d->tw_isServices->resizeColumnToContents(0);

    connect(d->pb_defRosterDetails, SIGNAL(clicked()), SLOT(defaultDetails()));

    connect(d->iss_servicesRoster, SIGNAL(currentItemChanged(QListWidgetItem *, QListWidgetItem *)),
            SLOT(isServices_iconsetSelected(QListWidgetItem *, QListWidgetItem *)));
    connect(d->tw_isServices, SIGNAL(currentItemChanged(QTreeWidgetItem *, QTreeWidgetItem *)),
            SLOT(isServices_selectionChanged(QTreeWidgetItem *)));
    connect(d->pb_servicesDetails, SIGNAL(clicked()), SLOT(servicesDetails()));
    isServices_selectionChanged(nullptr);

    connect(d->iss_customRoster, SIGNAL(currentItemChanged(QListWidgetItem *, QListWidgetItem *)),
            SLOT(isCustom_iconsetSelected(QListWidgetItem *, QListWidgetItem *)));
    connect(d->tw_customRoster, SIGNAL(currentItemChanged(QTreeWidgetItem *, QTreeWidgetItem *)),
            SLOT(isCustom_selectionChanged(QTreeWidgetItem *)));
    connect(d->tw_customRoster, SIGNAL(itemClicked(QTreeWidgetItem *, int)),
            SLOT(isCustom_selectionChanged(QTreeWidgetItem *)));

    connect(d->pb_customRosterDetails, SIGNAL(clicked()), SLOT(customDetails()));
    connect(d->le_customRoster, SIGNAL(textChanged(const QString &)), SLOT(isCustom_textChanged()));
    connect(d->pb_customRosterAdd, SIGNAL(clicked()), SLOT(isCustom_add()));
    connect(d->pb_customRosterDelete, SIGNAL(clicked()), SLOT(isCustom_delete()));
    isCustom_selectionChanged(nullptr);

#ifndef Q_OS_LINUX
    d->ck_systemPresence->hide();
#endif
    d->ck_useTransportIconsForContacts->setToolTip(
        tr("Toggles use of transport icons to the contacts, that use that transports."));

    // TODO: add ToolTip

    return w;
}

void OptionsTabIconsetRoster::applyOptions()
{
    if (!w || thread)
        return;

    IconsetRosterUI *d = static_cast<IconsetRosterUI *>(w);
    PsiOptions::instance()->setOption("options.iconsets.system-presence", d->ck_systemPresence->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.use-transport-icons",
                                      d->ck_useTransportIconsForContacts->isChecked());

    // roster - default
    {
        const Iconset is = d->iss_defRoster->iconset();
        if (!is.isEmpty()) {
            QFileInfo fi(is.fileName());
            PsiOptions::instance()->setOption("options.iconsets.status", fi.fileName());
        }
    }

    // roster - services
    {
        QString baseServicesPath = "options.iconsets.service-status";
        PsiOptions::instance()->removeOption(baseServicesPath, true);

        QTreeWidgetItemIterator it(d->tw_isServices);
        while (*it) {
            QString path = PsiOptions::instance()->mapPut(baseServicesPath, (*it)->data(0, ServiceRole).toString());
            PsiOptions::instance()->setOption(path + ".iconset", (*it)->data(0, IconsetRole).toString());
            ++it;
        }
    }

    // roster - custom
    {
        QString baseCustomStatusPath = "options.iconsets.custom-status";
        PsiOptions::instance()->removeOption(baseCustomStatusPath, true);

        int                     index = 0;
        QTreeWidgetItemIterator it(d->tw_customRoster);
        while (*it) {
            QString path = baseCustomStatusPath + ".a" + QString::number(index++);
            PsiOptions::instance()->setOption(path + ".regexp", (*it)->data(0, RegexpRole).toString());
            PsiOptions::instance()->setOption(path + ".iconset", (*it)->data(0, IconsetRole).toString());
            ++it;
        }
    }
}

void OptionsTabIconsetRoster::restoreOptions()
{
    if (!w || thread)
        return;

    IconsetRosterUI *d = static_cast<IconsetRosterUI *>(w);
    d->ck_useTransportIconsForContacts->setChecked(
        PsiOptions::instance()->getOption("options.ui.contactlist.use-transport-icons").toBool());

    d->ck_systemPresence->setChecked(PsiOptions::instance()->getOption("options.iconsets.system-presence").toBool());
    d->iss_defRoster->clear();
    d->iss_servicesRoster->clear();
    d->iss_customRoster->clear();

    QStringList loaded;

    d->setCursor(Qt::WaitCursor);

    QPalette customPal = d->palette();
    // customPal.setDisabled(customPal.inactive());
    d->tabWidget3->setEnabled(false);
    d->tabWidget3->setPalette(customPal);

    d->progress->show();
    d->progress->setValue(0);

    numIconsets    = countIconsets("/roster", loaded);
    iconsetsLoaded = 0;

    cancelThread();

    thread = new IconsetLoadThread(this, "/roster");
    thread->start();
}

bool OptionsTabIconsetRoster::event(QEvent *e)
{
    IconsetRosterUI *d = static_cast<IconsetRosterUI *>(w);
    if (e->type() == QEvent::User) { // iconset load event
        IconsetLoadEvent *le = static_cast<IconsetLoadEvent *>(e);

        if (thread != le->thread())
            return false;

        if (!numIconsets)
            numIconsets = 1;
        d->progress->setValue(int(float(100 * ++iconsetsLoaded / numIconsets)));

        auto i = le->iconset();
        if (i) {
            PsiIconset::instance()->stripFirstAnimFrame(*i);
            QFileInfo fi(i->fileName());

            // roster - default
            d->iss_defRoster->insert(*i);
            if (fi.fileName() == PsiOptions::instance()->getOption("options.iconsets.status"))
                d->iss_defRoster->lastItem()->setSelected(true);

            // roster - service
            d->iss_servicesRoster->insert(*i);

            // roster - custom
            d->iss_customRoster->insert(*i);
        }

        return true;
    } else if (e->type() == QEvent::User + 1) { // finish event
        // roster - service
        {
            // fill the QTreeWidget
            QTreeWidgetItemIterator it(d->tw_isServices);
            while (*it) {
                QTreeWidgetItem *i = *it;
                if (!i->data(0, ServiceRole).toString().isEmpty()) {
                    auto mapPath = PsiOptions::instance()->mapLookup("options.iconsets.service-status",
                                                                     i->data(0, ServiceRole).toString());
                    if (mapPath.has_value()) {
                        auto iss = PsiIconset::instance()->roster.find(
                            PsiOptions::instance()->getOption(*mapPath + ".iconset").toString());
                        if (iss != PsiIconset::instance()->roster.end()) {
                            i->setText(1, iss->name());
                            QFileInfo fi(iss->fileName());
                            i->setData(0, IconsetRole, fi.fileName());
                        }
                    }
                }
                ++it;
            }
        }

        // roster - custom
        {
            // Then, fill the QListView
            QTreeWidgetItem *last = nullptr;
            QStringList      customicons
                = PsiOptions::instance()->getChildOptionNames("options.iconsets.custom-status", true, true);
            for (const QString &base : std::as_const(customicons)) {
                QString          regexp = PsiOptions::instance()->getOption(base + ".regexp").toString();
                QString          icoset = PsiOptions::instance()->getOption(base + ".iconset").toString();
                QTreeWidgetItem *item   = new QTreeWidgetItem(d->tw_customRoster, last);
                last                    = item;

                item->setText(0, clipCustomText(regexp));
                item->setData(0, RegexpRole, regexp);

                auto iss = PsiIconset::instance()->roster.find(icoset);
                if (iss != PsiIconset::instance()->roster.end()) {
                    item->setText(1, iss->name());
                    QFileInfo fi(iss->fileName());
                    item->setData(0, IconsetRole, fi.fileName());
                }
            }
            d->tw_customRoster->resizeColumnToContents(0);
        }

        d->tabWidget3->setEnabled(true);
        // d->tabWidget3->setPalette(QPalette());

        connect(d->iss_defRoster, SIGNAL(currentItemChanged(QListWidgetItem *, QListWidgetItem *)),
                SIGNAL(dataChanged()));
        connect(d->iss_servicesRoster, SIGNAL(currentItemChanged(QListWidgetItem *, QListWidgetItem *)),
                SIGNAL(dataChanged()));
        connect(d->iss_customRoster, SIGNAL(currentItemChanged(QListWidgetItem *, QListWidgetItem *)),
                SIGNAL(dataChanged()));

        d->progress->hide();

        d->unsetCursor();
        thread = nullptr;

        return true;
    }

    return false;
}

void OptionsTabIconsetRoster::setData(PsiCon *psicon, QWidget *p)
{
    psi          = psicon;
    parentWidget = p;
}

void OptionsTabIconsetRoster::defaultDetails()
{
    IconsetRosterUI *d  = static_cast<IconsetRosterUI *>(w);
    const Iconset    is = d->iss_defRoster->iconset();
    if (!is.isEmpty()) {
        isDetails(is, parentWidget->parentWidget(), psi);
    }
}

void OptionsTabIconsetRoster::servicesDetails()
{
    IconsetRosterUI *d  = static_cast<IconsetRosterUI *>(w);
    const Iconset    is = d->iss_servicesRoster->iconset();
    if (!is.isEmpty()) {
        isDetails(is, parentWidget->parentWidget(), psi);
    }
}

void OptionsTabIconsetRoster::customDetails()
{
    IconsetRosterUI *d  = static_cast<IconsetRosterUI *>(w);
    const Iconset    is = d->iss_customRoster->iconset();
    if (!is.isEmpty()) {
        isDetails(is, parentWidget->parentWidget(), psi);
    }
}

//------------------------------------------------------------

void OptionsTabIconsetRoster::isServices_iconsetSelected(QListWidgetItem *item, QListWidgetItem *)
{
    if (!item)
        return;

    IconsetRosterUI *d  = static_cast<IconsetRosterUI *>(w);
    QTreeWidgetItem *it = d->tw_isServices->currentItem();
    if (!it)
        return;

    auto is = static_cast<IconWidgetItem *>(item)->iconset();
    if (is.isEmpty())
        return;

    it->setText(1, is.name());
    QFileInfo fi(is.fileName());
    it->setData(0, IconsetRole, fi.fileName());
}

void OptionsTabIconsetRoster::isServices_selectionChanged(QTreeWidgetItem *it)
{
    IconsetRosterUI *d = static_cast<IconsetRosterUI *>(w);
    d->iss_servicesRoster->setEnabled(it != nullptr);
    d->pb_servicesDetails->setEnabled(it != nullptr);
    d->iss_servicesRoster->clearSelection();
    if (!it)
        return;

    QString name = it->data(0, IconsetRole).toString();
    if (name.isEmpty())
        return;

    emit noDirty(true);
    for (int row = 0; row < d->iss_servicesRoster->count(); row++) {
        IconWidgetItem *item = static_cast<IconWidgetItem *>(d->iss_servicesRoster->item(row));
        auto            is   = item->iconset();
        if (!is.isEmpty()) {
            QFileInfo fi(is.fileName());
            if (fi.fileName() == name) {
                emit noDirty(true);
                item->setSelected(true);
                d->iss_servicesRoster->scrollToItem(item);
                emit noDirty(false);
                break;
            }
        }
    }
    qApp->processEvents();
    emit noDirty(false);
}

//------------------------------------------------------------

void OptionsTabIconsetRoster::isCustom_iconsetSelected(QListWidgetItem *item, QListWidgetItem *)
{
    if (!item)
        return;

    IconsetRosterUI *d  = static_cast<IconsetRosterUI *>(w);
    QTreeWidgetItem *it = d->tw_customRoster->currentItem();
    if (!it)
        return;

    auto is = static_cast<IconWidgetItem *>(item)->iconset();
    if (is.isEmpty())
        return;

    it->setText(1, is.name());
    QFileInfo fi(is.fileName());
    it->setData(0, IconsetRole, fi.fileName());
}

void OptionsTabIconsetRoster::isCustom_selectionChanged(QTreeWidgetItem *it)
{
    IconsetRosterUI *d = static_cast<IconsetRosterUI *>(w);
    d->iss_customRoster->setEnabled(it != nullptr);
    d->pb_customRosterDetails->setEnabled(it != nullptr);
    // d->pb_customRosterAdd->setEnabled( it != 0 );
    d->pb_customRosterDelete->setEnabled(it != nullptr);
    d->le_customRoster->setEnabled(it != nullptr);
    d->iss_customRoster->clearSelection();
    if (!it)
        return;

    QString name = it->data(0, IconsetRole).toString();
    if (name.isEmpty())
        return;

    emit noDirty(true);
    d->le_customRoster->setText(it->data(0, RegexpRole).toString());

    for (int row = 0; row < d->iss_customRoster->count(); row++) {
        IconWidgetItem *item = static_cast<IconWidgetItem *>(d->iss_customRoster->item(row));
        auto            is   = item->iconset();
        if (!is.isEmpty()) {
            QFileInfo fi(is.fileName());
            if (fi.fileName() == name) {
                item->setSelected(true);
                d->iss_customRoster->scrollToItem(item);
                break;
            }
        }
    }
    qApp->processEvents();
    emit noDirty(false);
}

void OptionsTabIconsetRoster::isCustom_textChanged()
{
    IconsetRosterUI *d    = static_cast<IconsetRosterUI *>(w);
    QTreeWidgetItem *item = d->tw_customRoster->currentItem();
    if (!item)
        return;

    item->setText(0, clipCustomText(d->le_customRoster->text()));
    item->setData(0, RegexpRole, d->le_customRoster->text());
}

void OptionsTabIconsetRoster::isCustom_add()
{
    IconsetRosterUI *d = static_cast<IconsetRosterUI *>(w);

    QString       def;
    const Iconset iconset = d->iss_defRoster->iconset();
    if (!iconset.isEmpty()) {
        QFileInfo fi(iconset.fileName());
        def = fi.fileName();
    } else
        qWarning("OptionsTabIconsetRoster::isCustom_add(): 'def' is null!");

    QTreeWidgetItem *item = new QTreeWidgetItem(d->tw_customRoster);
    auto             i    = PsiIconset::instance()->roster.find(def);
    if (i != PsiIconset::instance()->roster.end()) {
        item->setText(1, i->name());

        QFileInfo fi(i->fileName());
        item->setData(0, IconsetRole, fi.fileName());
    }

    d->tw_customRoster->setCurrentItem(item);
    emit dataChanged();

    d->le_customRoster->setFocus();
}

void OptionsTabIconsetRoster::isCustom_delete()
{
    IconsetRosterUI *d    = static_cast<IconsetRosterUI *>(w);
    QTreeWidgetItem *item = d->tw_customRoster->currentItem();
    if (!item)
        return;

    delete item;
    isCustom_selectionChanged(nullptr);
    d->tw_customRoster->clearSelection();
    emit dataChanged();
}

QString OptionsTabIconsetRoster::clipCustomText(QString s)
{
    if (s.length() > 10) {
        s = s.left(9);
        s += "...";
    }

    return s;
}

void OptionsTabIconsetRoster::cancelThread()
{
    if (thread) {
        threadCancelled.lock();
        thread->cancelled = true;
        threadCancelled.unlock();

        thread = nullptr;
    }
}
