/* SPDX-License-Identifier: GPL-2.0-or-later */
// Test-only Qt generic plugin. Drives the real executable through its actual
// scrollbar and inspects rendered Qt widgets, without linking Psi internals.
#include <QAbstractScrollArea>
#include <QApplication>
#include <QContextMenuEvent>
#include <QMenu>
#include <QPushButton>
#include <QPointer>
#include <QDesktopServices>
#include <QDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QUrl>
#include <QFrame>
#include <QFile>
#include <QGenericPlugin>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextEdit>
#include <QTimer>
#include <QTreeView>
#include <QUuid>
#include <QtTest>

class Probe final : public QObject {
public:
    Probe()
    {
        auto *timer = new QTimer(this);
        timer->setInterval(25);
        connect(timer, &QTimer::timeout, this, [this] { tick(); });
        timer->start();
    }

private:
    int  phase_ = 0, settled_ = 0, originalMaximum_ = 0;
    QString quotedText_;
    QString replyText_ = QStringLiteral("Native runtime reply %1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    void quoteMessage(QAbstractScrollArea *area)
    {
        QFrame *source = nullptr;
        for (auto *row : area->viewport()->findChildren<QFrame *>("mamMessageRow")) {
            if (row->isVisible() && !row->property("_psiMamInformational").toBool()
                && QRect(row->mapTo(area->viewport(), QPoint()), row->size()).intersects(area->viewport()->rect())) {
                source = row;
                break;
            }
        }
        if (!source)
            qFatal("MAM_PROBE_REPLY_FAILURE no visible message");
        quotedText_ = source->findChild<QTextEdit *>("mamBody")->toPlainText();
        QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(2, 2), source->mapToGlobal(QPoint(2, 2)));
        QApplication::sendEvent(source, &event);
        auto *menu = area->findChild<QMenu *>("mamMessageContextMenu");
        auto *quote = menu ? menu->findChild<QAction *>("mamQuoteMessage") : nullptr;
        if (!quote || !quote->isEnabled())
            qFatal("MAM_PROBE_REPLY_FAILURE no room-assigned reply identifier");
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(quote).center());
        auto *preview = area->window()->findChild<QWidget *>("composerReplyPreview");
        auto *excerpt = preview ? preview->findChild<QTextEdit *>("previewText") : nullptr;
        if (!preview || !preview->isVisible() || !excerpt || !excerpt->isReadOnly()
            || excerpt->toPlainText() != quotedText_)
            qFatal("MAM_PROBE_REPLY_FAILURE composer context was not shown");
        QTextEdit *editor = nullptr;
        for (auto *candidate : preview->parentWidget()->findChildren<QTextEdit *>())
            if (!candidate->isReadOnly() && candidate->isEnabled()) {
                editor = candidate;
                break;
            }
        if (!editor)
            qFatal("MAM_PROBE_REPLY_FAILURE no writable composer");
        phase_ = 3;
        editor->setFocus();
        editor->setPlainText(replyText_);
        QTest::keyClick(editor, Qt::Key_Return);
        if (preview->isVisible())
            qFatal("MAM_PROBE_REPLY_FAILURE sending did not consume composer context");
        qInfo() << "MAM_PROBE_REPLY_SENT";
    }

    QWidget focusSink_;
    QString mdsCommand_, mdsReport_;
    void displayedSync(QAbstractScrollArea *area)
    {
        QFile control(qEnvironmentVariable("MDS_PROBE_CONTROL"));
        if (!control.open(QIODevice::ReadOnly))
            return;
        const QString command = QString::fromUtf8(control.readAll()).trimmed();
        if (command != mdsCommand_) {
            if (command == QStringLiteral("active")) {
                area->window()->activateWindow();
                QApplication::setActiveWindow(area->window());
                focusSink_.hide();
            } else if (command == QStringLiteral("inactive")) {
                focusSink_.show();
                focusSink_.activateWindow();
                QApplication::setActiveWindow(&focusSink_);
            } else {
                return;
            }
            mdsCommand_ = command;
        }
        const bool active = area->window()->isActiveWindow();
        if (active != (command == QStringLiteral("active")))
            return;
        int last = 0, boundary = 0;
        for (auto *row : area->viewport()->findChildren<QFrame *>("mamMessageRow")) {
            const auto *body = row->findChild<QTextEdit *>("mamBody");
            if (!body)
                continue;
            const auto match = QRegularExpression(QStringLiteral("^MDS message (\\d+)$")).match(body->toPlainText());
            if (!match.hasMatch())
                continue;
            const int number = match.captured(1).toInt();
            last = qMax(last, number);
            if (row->property("_psiMamUnreadBoundary").toBool())
                boundary = number;
        }
        const QString report = QStringLiteral("MDS_PROBE mode=%1 last=%2 unread=%3 boundary=%4")
            .arg(command).arg(last).arg(area->property("mattermostOverlayBottomBadgeText").toString().toInt())
            .arg(boundary);
        if (report != mdsReport_) {
            mdsReport_ = report;
            qInfo().noquote() << report;
        }
    }

    QString trafficCommand_, trafficReport_;
    void mucTraffic()
    {
        QTreeView *view = nullptr;
        for (auto *widget : QApplication::allWidgets())
            if (widget->inherits("GCUserView") && widget->isVisible()) {
                view = qobject_cast<QTreeView *>(widget);
                break;
            }
        if (!view || !view->model())
            return;
        QFile control(qEnvironmentVariable("MUC_TRAFFIC_CONTROL"));
        if (!control.open(QIODevice::ReadOnly))
            return;
        const QString command = QString::fromUtf8(control.readAll()).trimmed();
        if (command != trafficCommand_) {
            if (command == QStringLiteral("bottom"))
                view->scrollToBottom();
            else if (command == QStringLiteral("top"))
                view->scrollToTop();
            trafficCommand_ = command;
        }
        QStringList nicks;
        auto *model = view->model();
        int total = 0;
        for (int i = 0; i < model->rowCount(); ++i) {
            const auto group = model->index(i, 0);
            total += model->rowCount(group);
            if (!view->isExpanded(group))
                continue;
            for (int j = 0; j < model->rowCount(group); ++j) {
                const auto row = model->index(j, 0, group);
                if (view->visualRect(row).intersects(view->viewport()->rect()))
                    nicks.append(row.data().toString());
            }
        }
        nicks.sort();
        const auto report = QStringLiteral("MUC_TRAFFIC_VISIBLE mode=%1 total=%2 nicks=%3")
                                .arg(command).arg(total).arg(nicks.join(QLatin1Char(',')));
        if (trafficReport_ != report) {
            trafficReport_ = report;
            qInfo().noquote() << report;
        }
    }

    int rcLast_ = -1;
    int rcSeekSample_ = -1;
    QString rcCommand_;
    QPointer<QWidget> rcClosing_;
    bool rcClosePending_ = false;
    QString rcJoinCommand_;
    bool rcJoinPending_ = false;
    int rcKicks_ = 0;
    void rcJoin()
    {
        QFile control(qEnvironmentVariable("RC_RUNTIME_CONTROL"));
        if (!control.open(QIODevice::ReadOnly))
            return;
        const auto command = QString::fromUtf8(control.readAll()).trimmed();
        if (command.startsWith(QStringLiteral("join:")) && command != rcJoinCommand_) {
            rcJoinCommand_ = command;
            rcJoinPending_ = true;
            const QUrl uri(QStringLiteral("xmpp:") + qEnvironmentVariable("RC_RUNTIME_ROOM") + QStringLiteral("?join"));
            if (!QDesktopServices::openUrl(uri))
                qFatal("RC_MUC_PROBE failed to open join URI");
        }
        if (!rcJoinPending_)
            return;
        for (auto *widget : QApplication::allWidgets()) {
            if (!widget->inherits("MUCJoinDlg") || !widget->isVisible())
                continue;
            auto *nick = widget->findChild<QLineEdit *>("le_nick");
            if (!nick)
                qFatal("RC_MUC_PROBE no join nickname field");
            nick->setText(QStringLiteral("Reader"));
            rcJoinPending_ = false;
            if (!QMetaObject::invokeMethod(widget, "accept", Qt::DirectConnection))
                qFatal("RC_MUC_PROBE join accept unavailable");
            qInfo().noquote() << QStringLiteral("RC_MUC_JOIN_REQUEST %1").arg(command);
            return;
        }
    }

    void rcRuntime(QAbstractScrollArea *area)
    {
        // Observe and dismiss the real non-modal kick notification. A
        // disabled composer verifies that the client processed removal.
        QWidget *dialog = area;
        while (dialog && !dialog->inherits("GCMainDlg"))
            dialog = dialog->parentWidget();
        if (dialog && !qEnvironmentVariable("RC_RUNTIME_ROOM").isEmpty()) {
            auto *composer = dialog->findChild<QWidget *>("mle");
            QWidget *editor = nullptr;
            if (composer)
                for (auto *child : composer->findChildren<QWidget *>())
                    if (child->inherits("ChatEdit")) {
                        editor = child;
                        break;
                    }
            if (editor && !editor->isEnabled()) {
                for (auto *box : dialog->findChildren<QMessageBox *>()) {
                    if (box->isVisible() && box->text().contains(QStringLiteral("RC forced removal"))) {
                        ++rcKicks_;
                        box->accept();
                        qInfo().noquote() << QStringLiteral("RC_MUC_KICKED count=%1").arg(rcKicks_);
                        break;
                    }
                }
            }
            if (editor && editor->isEnabled() && rcKicks_ > 0 && !rcJoinCommand_.isEmpty())
                if (property("rcComposerReady").toString() != rcJoinCommand_) {
                    setProperty("rcComposerReady", rcJoinCommand_);
                    qInfo().noquote() << QStringLiteral("RC_MUC_COMPOSER_READY %1").arg(rcJoinCommand_);
                }
        }
        QFile control(qEnvironmentVariable("RC_RUNTIME_CONTROL"));
        if (control.open(QIODevice::ReadOnly)) {
            const auto command = QString::fromUtf8(control.readAll()).trimmed();
            if (command != rcCommand_) {
                QWidget *room = area;
                while (room && !room->inherits("GCMainDlg"))
                    room = room->parentWidget();
                if (!room)
                    qFatal("RC_MUC_PROBE no room ancestor");
                rcCommand_ = command;
                if (command.startsWith(QStringLiteral("stats:"))) {
                    QString stats;
                    if (!QMetaObject::invokeMethod(area, "rcMemoryStats", Qt::DirectConnection,
                                                   Q_RETURN_ARG(QString, stats)))
                        qFatal("RC_MUC_PROBE memory stats unavailable");
                    qInfo().noquote() << QStringLiteral("RC_MODEL_STATS %1 %2").arg(command, stats);
                    return;
                }
                if (command.startsWith(QStringLiteral("seek:"))) {
                    const int sample = command.mid(5).toInt();
                    bool evicted = false;
                    if (!QMetaObject::invokeMethod(area, "rcSeekEvictedMessage", Qt::DirectConnection,
                            Q_RETURN_ARG(bool, evicted), Q_ARG(QString, QStringLiteral("rc-%1").arg(sample)))
                        || !evicted)
                        qFatal("RC_MUC_PROBE requested sample is not an evicted known message");
                    rcSeekSample_ = sample;
                    return;
                }
                if (command.startsWith(QStringLiteral("clear:"))) {
                    // Exercise the same slot as the confirmed Clear action.
                    if (!QMetaObject::invokeMethod(room, "doClear", Qt::DirectConnection))
                        qFatal("RC_MUC_PROBE clear slot unavailable");
                    rcLast_ = -1;
                    qInfo().noquote() << QStringLiteral("RC_MUC_CLEARED %1").arg(command);
                    return;
                }
                if (command == QStringLiteral("close")) {
                    rcClosing_ = room;
                    rcClosePending_ = true;
                    room->close();
                    return;
                }
            }
        }
        int last = -1;
        const auto rows = area->viewport()->findChildren<QFrame *>("mamMessageRow");
        static const QRegularExpression marker(QStringLiteral("^RC sample (\\d+) "));
        for (const auto *row : rows) {
            const auto *body = row->findChild<QTextEdit *>("mamBody");
            if (!body)
                continue;
            const auto match = marker.match(body->toPlainText());
            if (match.hasMatch()) {
                const int sample = match.captured(1).toInt();
                last = qMax(last, sample);
                if (sample == rcSeekSample_ && row->isVisible()) {
                    qInfo().noquote() << QStringLiteral("RC_MUC_SEEK_OK sample=%1").arg(sample);
                    rcSeekSample_ = -1;
                }
            }
        }
        if (last > rcLast_) {
            rcLast_ = last;
            qInfo().noquote() << QStringLiteral("RC_MUC_PROBE last=%1 widgets=%2")
                                    .arg(last).arg(rows.size());
        }
    }

    void tick()
    {
        if (rcClosePending_ && rcClosing_.isNull()) {
            rcClosePending_ = false;
            qInfo().noquote() << "RC_MUC_DESTROYED";
        }
        if (qEnvironmentVariable("MAM_RUNTIME_PROBE_MODE") == QStringLiteral("rc-runtime"))
            rcJoin();
        if (qEnvironmentVariable("MAM_RUNTIME_PROBE_MODE") == QStringLiteral("muc-traffic")) {
            mucTraffic();
            return;
        }
        if (phase_ == 2)
            return;
        QAbstractScrollArea *area = nullptr;
        for (auto *widget : QApplication::allWidgets())
            if (widget->inherits("MamChatWidget") && widget->isVisible()) {
                area = qobject_cast<QAbstractScrollArea *>(widget);
                break;
            }
        if (!area)
            return;
        if (qEnvironmentVariable("MAM_RUNTIME_PROBE_MODE") == QStringLiteral("rc-runtime")) {
            rcRuntime(area);
            return;
        }
        if (qEnvironmentVariable("MAM_RUNTIME_PROBE_MODE") == QStringLiteral("displayed-sync")) {
            displayedSync(area);
            return;
        }
        int        measured = 0, visiblePixels = 0, materialized = 0, middle = -1;
        bool       fallback = false;
        const auto viewport = area->viewport();
        const auto rows     = viewport->findChildren<QFrame *>("mamMessageRow");
        const int  total    = qEnvironmentVariableIntValue("MAM_RUNTIME_MESSAGE_COUNT");
        for (const auto *row : rows) {
            const auto *body = row->findChild<QTextEdit *>("mamBody");
            if (!body)
                continue;
            const QString text = body->toPlainText();
            fallback |= text.contains("cannot position messages by index");
            if (row->property("_psiMamInformational").toBool())
                continue;
            ++materialized;
            measured += row->height();
            const auto rect = QRect(row->mapTo(viewport, QPoint()), row->size()).intersected(viewport->rect());
            visiblePixels += rect.height();
            const auto match = QRegularExpression("Runtime message (\\d+)").match(text);
            if (!rect.isEmpty() && match.hasMatch()) {
                const int number = match.captured(1).toInt();
                if (number >= total / 4 && number <= total * 3 / 4)
                    middle = number;
            }
        }
        auto *bar = area->verticalScrollBar();
        if (phase_ == 3) {
            for (const auto *row : rows) {
                const auto *body = row->findChild<QTextEdit *>("mamBody");
                if (!body || body->toPlainText() != replyText_)
                    continue;
                const auto *preview = row->findChild<QWidget *>("mamReplyPreview");
                const auto *excerpt = preview ? preview->findChild<QTextEdit *>("previewText") : nullptr;
                // Finding the text in a child document does not prove that the
                // quote participates in layout: a missing layout attachment
                // used to leave its entire excerpt clipped behind a 6px card.
                if (excerpt && excerpt->toPlainText() == quotedText_ && preview->isVisible()
                    && preview->rect().contains(QRect(excerpt->mapTo(preview, QPoint()), excerpt->size()))
                    && excerpt->viewport()->height() >= excerpt->fontMetrics().height()
                    && row->rect().contains(QRect(preview->mapTo(row, QPoint()), preview->size()))
                    && body->mapTo(row, QPoint()).y() >= preview->mapTo(row, QPoint()).y() + preview->height()) {
                    qInfo() << "MAM_PROBE_REPLY_RENDERED";
                    phase_ = 2;
                    return;
                }
            }
            return;
        }
        if (phase_ == 0) {
            // Real materialized heights and clipped viewport coverage, not
            // estimated logical heights or a production fill-helper call.
            const bool filled = measured >= viewport->height() * 3 / 2 && visiblePixels >= viewport->height() - 2
                && bar->value() == bar->maximum();
            settled_ = filled ? settled_ + 1 : 0;
            if (settled_ < 3)
                return;
            qInfo().noquote() << "MAM_PROBE_INITIAL_FILLED measured=" << measured << "viewport=" << viewport->height()
                              << "visiblePixels=" << visiblePixels << "widgets=" << materialized;
            const auto mode = qEnvironmentVariable("MAM_RUNTIME_PROBE_MODE");
            if (mode == "message-actions") {
                quoteMessage(area);
                return;
            }
            if (mode == "initial" || mode.isEmpty()) {
                phase_ = 2;
                return;
            }
            phase_           = 1;
            originalMaximum_ = bar->maximum();
            bar->setSliderDown(true);
            bar->setSliderPosition(bar->maximum() / 2);
            bar->setSliderDown(false);
            qInfo() << "MAM_PROBE_SEEK_STARTED maximum=" << originalMaximum_;
        } else if (phase_ == 1) {
            if (qEnvironmentVariable("MAM_RUNTIME_PROBE_MODE") == "fallback") {
                if (fallback && materialized > 0 && bar->maximum() < originalMaximum_ / 2) {
                    qInfo() << "MAM_PROBE_SEEK_FALLBACK widgets=" << materialized;
                    phase_ = 2;
                }
            } else if (middle >= 0 && visiblePixels >= viewport->height() - 2 && materialized <= 160) {
                qInfo() << "MAM_PROBE_SEEK_FILLED messageNumber=" << middle << "widgets=" << materialized;
                phase_ = 2;
            }
        }
    }
};
class ProbePlugin final : public QGenericPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QGenericPluginFactoryInterface" FILE "probe.json")
public:
    QObject *create(const QString &name, const QString &) override
    {
        return name == "mam-history-probe" ? new Probe : nullptr;
    }
};
#include "probe.moc"
