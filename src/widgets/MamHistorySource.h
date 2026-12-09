/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "messageview.h"
#include <QHash>
#include <QList>
#include <QMap>
#include <QMetaType>
#include <QSet>
#include <QStringList>
#include <QSharedDataPointer>
#include <QVector>

class MamChatWidget;

// Logical archive topology and resident message data. No widgets, pixels,
// scrollbar policy or XMPP XML: the view supplies demand and the transport
// supplies a bounded, decoded page. RSM positions describe events, never rows.
class MamHistorySource {
public:
    static constexpr int MinRequestEvents = 15;
    static constexpr int MaxRequestEvents = 40;
    struct Row {
        QString       key;
        MessageView   message;
        struct Aliases : QSharedData {
            QStringList stanza, displayed;
            QString rankUid;
        };
        // A normal row uses the IDs already carried by MessageView. Only
        // merged deliveries and edits allocate additional aliases.
        QSharedDataPointer<Aliases> aliases;
        // A stable row identity is not a proof that its current revision
        // was persisted. Keep a process-local revision token and the
        // committed event ID of that revision separately from historyId().
        quint64 payloadRevision = 0;
        qint64 committedRevisionId = 0;
        quint64 evictedTextHash = 0;
        int archiveRank = -1;
        bool payloadEvicted = false;
        bool archiveSampled = false;

        QString archiveCursor() const
        {
            return aliases && !aliases->rankUid.isEmpty() ? aliases->rankUid : message.archiveId();
        }
        void setArchiveRank(int rank, const QString &uid)
        {
            archiveRank = rank;
            if (uid == message.archiveId()) {
                if (aliases)
                    aliases->rankUid.clear();
            } else {
                if (!aliases)
                    aliases = new Aliases;
                aliases->rankUid = uid;
            }
        }

        bool hasStanzaId(const QString &id) const
        {
            return !id.isEmpty() && (id == message.messageId() || id == message.replaceId()
                                     || (aliases && aliases->stanza.contains(id)));
        }
        bool hasDisplayedId(const QString &id) const
        {
            return !id.isEmpty() && (id == message.displayedSyncId() || (aliases && aliases->displayed.contains(id)));
        }
        void addStanzaId(const QString &id)
        {
            if (!id.isEmpty() && !hasStanzaId(id)) {
                if (!aliases)
                    aliases = new Aliases;
                aliases->stanza.append(id);
            }
        }
        void addDisplayedId(const QString &id)
        {
            if (!id.isEmpty() && !hasDisplayedId(id)) {
                if (!aliases)
                    aliases = new Aliases;
                aliases->displayed.append(id);
            }
        }
        template<typename Visitor> void forEachStanzaId(Visitor visit) const
        {
            if (!message.messageId().isEmpty())
                visit(message.messageId());
            if (!message.replaceId().isEmpty() && message.replaceId() != message.messageId())
                visit(message.replaceId());
            if (aliases)
                for (const auto &id : aliases->stanza)
                    visit(id);
        }
        template<typename Visitor> void forEachDisplayedId(Visitor visit) const
        {
            if (!message.displayedSyncId().isEmpty())
                visit(message.displayedSyncId());
            if (aliases)
                for (const auto &id : aliases->displayed)
                    visit(id);
        }
        void replaceMessage(const MessageView &view)
        {
            const auto previous = message;
            const auto cursor = archiveRank >= 0 ? archiveCursor() : QString();
            message = view;
            if (aliases) {
                aliases->stanza.removeAll(message.messageId());
                aliases->stanza.removeAll(message.replaceId());
                aliases->displayed.removeAll(message.displayedSyncId());
                if (aliases->stanza.isEmpty() && aliases->displayed.isEmpty() && aliases->rankUid.isEmpty())
                    aliases = nullptr;
            }
            addStanzaId(previous.messageId());
            addStanzaId(previous.replaceId());
            addDisplayedId(previous.displayedSyncId());
            if (archiveRank >= 0)
                setArchiveRank(archiveRank, cursor);
        }
    };
    struct Window {
        int  first = -1, last = -1;
        bool serverReported = false, stable = true;
    };
    struct Request {
        enum Kind { None, Before, After, Index } kind = None;
        QString cursor;
        int     index = -1;
        int     limit = MaxRequestEvents, snapshotCount = -1;
        int     first = -1, last = -1;
        quint64 generation = 0;
        bool    isolatedGap = false; // A single RSM event between two verified archive windows.
    };

    const QList<Row> &rows() const { return rows_; }
    void              insertRow(int at, const Row &row)
    {
        rows_.insert(at, row);
        rebuild();
    }
    void removeRow(int at)
    {
        eraseKnownRows(at, 1);
        rebuild();
    }
    int     knownCount() const { return rows_.size(); }
    int     itemCount() const { return logicalCount_; }
    int     logicalIndex(int knownIndex) const;
    int     knownIndex(int logicalIndex) const;
    int     indexOfKey(const QString &) const;
    QString keyAt(int logicalIndex) const;
    bool    isAvailable(int logicalIndex) const
    {
        const int at = knownIndex(logicalIndex);
        return at >= 0 && !rows_.at(at).payloadEvicted;
    }
    bool    isVirtual() const { return virtual_; }
    bool    canSeek() const { return count_ >= 0 && !indexRejected_; }
    qint64  estimatedTotalMessages() const { return estimatedTotal_; }
    qreal   visibleRatio() const;
    int     archiveCount() const { return count_; }

    // UID order comes from the archive, including non-rendered events. Empty
    // row keys mean protocol-only events. Aliases may name one corrected row.
    void    observePage(const QStringList &uids, const QStringList &keys, int count, int firstIndex,
                        const QString &before = {}, const QString &after = {}, bool tailChain = false, bool stable = true);
    void    restoreSnapshot(int count, const QString &lastUid);
    void    enableVirtual();
    void    rejectIndex();
    void    rebuild();
    void    clear();
    Request requestForRange(int first, int last, int limit, quint64 generation, bool preferIndex = false) const;
    int     rankOfUid(const QString &uid) const { return uidRanks_.value(uid, -1); }
    QString closestKnownKey(int eventIndex) const;
    int     logicalPositionForEvent(int eventIndex) const;
    void    beginNavigation(const Request &);
    Request continueNavigation(const Request &, bool queryComplete, bool wantMore = false);
    int     navigationTarget() const { return navigationTarget_; }
    bool    lastPageHasMessage() const { return lastPageHasMessage_; }
    bool    lastPageWasIndexed() const { return lastPageServerReported_; }
    const QSet<QString>   &lastPageMessageKeys() const { return lastPageMessageKeys_; }
    int                    lastPageFirstIndex() const { return lastPageFirstIndex_; }
    bool                   navigationStalled() const { return navigationStalled_; }
    const QVector<Window> &windows() const { return windows_; }

private:
    friend class MamChatWidget;
    QList<Row>              rows_;
    QHash<QString, int>     uidRanks_;
    QMap<int, QString>      rankUids_;
    qint64                  sampledEventCount_ = 0;
    int                     sampledMessageCount_ = 0;
    void eraseKnownRows(int first, int count);
    QVector<Window>         windows_;
    QVector<int>            positions_;
    QHash<QString, int>     indexes_;
    int                     count_ = -1, logicalCount_ = 0, tailFirst_ = -1;
    qint64                  estimatedTotal_ = 0;
    bool                    virtual_ = false, indexRejected_ = false;
    QStringList             lastPageUids_;
    QSet<QString>           lastPageMessageKeys_;
    int                     lastPageFirstIndex_ = -1;
    bool                    lastPageHasMessage_ = false, lastPageServerReported_ = false;
    int                     navigationTarget_   = -1;
    bool                    navigationWasIndex_ = false, navigationStalled_ = false;
    QString                 navigationRightCursor_;
    QSet<QString>           navigationCursors_;
};

Q_DECLARE_METATYPE(MamHistorySource::Request)
