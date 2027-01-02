/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "../../plugins/include/nativechatrenderer.h"
#include "../../plugins/include/nativechatthemeprovider.h"
#include "LongListWidget.h"
#include "MamHistorySource.h"
#include "chattimestamp.h"
#include "messageview.h"
#include "../forwardselection.h"
#include <QPixmap>
#include <QPointer>
#include <functional>
#include <memory>
#include <optional>

#include <QCache>
#include <QHash>
#include <QList>
#include <QSet>
#include <QVector>

class FileSharingDeviceOpener;
class FileSharingItem;
class ChatMessageText;
class QTemporaryDir;
class QFrame;
class MessagePreview;
class QLabel;
class QResizeEvent;
class QWheelEvent;
class QShowEvent;
class QHideEvent;
class QTimer;
class QPropertyAnimation;
class QPushButton;
class QMenu;
class QGraphicsOpacityEffect;

class MamChatWidget final : public Mattermost::LongListWidget {
    Q_OBJECT
    // The log around the messages comes from the theme. A style sheet can
    // override it: MamChatWidget { qproperty-hoverHighlight: true; }
    Q_PROPERTY(bool hoverHighlight READ hoverHighlight WRITE setStyleHoverHighlight)
    Q_PROPERTY(bool autoCopyTextSelection READ autoCopyTextSelection)
    Q_PROPERTY(QColor backgroundColor READ backgroundColor WRITE setStyleBackgroundColor)
    // A file or resource path, or "none" to drop the theme's image.
    Q_PROPERTY(QString backgroundImage READ backgroundImage WRITE setStyleBackgroundImage)
    // "tile" or "scale".
    Q_PROPERTY(QString backgroundImageMode READ backgroundImageMode WRITE setStyleBackgroundImageMode)
public:
    explicit MamChatWidget(QWidget *parent = nullptr);
    ~MamChatWidget() override;

    // This is the presentation/model seam. No network requests or SQL in the widget.
    // Returns the stable row key. A nonzero revision token identifies only
    // the payload installed by this delivery, not an older replay.
    QString appendMessage(const MessageView &view, quint64 *payloadRevision = nullptr);
    quint64 historyGeneration() const { return historyGeneration_; }
    void confirmHistoryId(quint64 generation, const QString &key, quint64 payloadRevision, qint64 eventId,
                          bool sessionOnly = false);
    // Returning false means the retry could not start (e.g. account offline).
    bool offerSendRetry(quint64 generation, const QString &key, quint64 payloadRevision, std::function<bool()> retry);
    using PayloadResult = std::function<void(QHash<qint64, MessageView>, bool)>;
    using PayloadLoader = std::function<void(const QList<qint64> &, PayloadResult)>;
    void setHistoryPayloadLoader(PayloadLoader loader);
    int residentMessageCount() const;
    static constexpr int RecentPayloadLimit = 100;
    int  prependArchivePage(const QList<QPair<QString, MessageView>> &page);
    void clearMessages();
    // Transient visual tail: never enters the history/search/unread model.
    struct LiveDraft {
        QString key, nick, text;
        bool local = false, synchronized = true;
    };
    void setLiveDrafts(const QList<LiveDraft> &drafts);
    // Search loaded model rows, including rows whose QWidget has been evicted.
    bool findText(const QString &text, bool backward = false, bool caseSensitive = false, bool restart = false,
                  bool fromEdge = false, bool wrap = true);
    void setHistoryBrowserMode(bool enabled) { historyBrowserMode_ = enabled; }
    bool isHistoryBrowserMode() const { return historyBrowserMode_; }
    void setHistoryContextEnabled(bool enabled) { historyContextEnabled_ = enabled; }
    std::optional<MessageView> focusedHistoryMessage() const;
    bool scrollToArchiveMessage(const QString &uid);
    void clearTextSearch();
    int  currentSearchIndex() const;
    void setHistoryLoading(bool loading);
    void setHistoryExhausted(bool exhausted);
    void setNewerHistoryExhausted(bool exhausted) { newerHistoryExhausted_ = exhausted; }
    // Continue an explicit pixel demand after a completed source page.
    void maybeContinueInitialHistoryFill();
    void stopHistoryFill();
    bool historyExhausted() const { return historyExhausted_; }
    int  messageCount() const { return items_.size(); }
#ifdef PSI_RC_MUC_RUNTIME_TEST
    // Integration-only snapshot; no data is retained or copied by the probe.
    Q_INVOKABLE QString rcMemoryStats() const;
    Q_INVOKABLE bool rcSeekEvictedMessage(const QString &messageId);
#endif
    // File items from the loaded message model, including non-materialized rows.
    // Used only for a group chat whose MAM/EDB media index has no matching item.
    QList<QPointer<FileSharingItem>> loadedMediaItems() const;
    // Resolve an XEP-0461 reference against cached room messages. Returns
    // false for unknown or ambiguous references, including old room id values.
    bool replyReferencesLocalMessage(const ChatReply &reply) const;
    const MamHistorySource &historySource() const { return historySource_; }
    void                    restoreArchiveSnapshot(int count, const QString &lastUid);
    void observeArchivePage(const QStringList &uids, int count, int firstIndex, const QString &before = {},
                            const QString &after = {}, bool tailChain = true, bool stable = true);
    void cancelArchiveRanges();
    void completeArchiveRange(const MamHistorySource::Request &, bool success, const QString &error = {},
                              bool queryComplete = false);
    // Dynamic MAM stanza budget inferred from measured message heights.
    // Includes receipt/marker allowance but never exceeds HistorySync's 40.
    int  suggestedOlderHistoryPageSize() const;
    // An explicit seek is a navigation intent, not initial open-at-end.
    void scrollToIndex(int                                   index,
                       Mattermost::LongListWidget::Alignment alignment
                       = Mattermost::LongListWidget::Alignment::EnsureVisible);

    void           setGroupChat(bool enabled)
    {
        if (groupChat_ != enabled) {
            groupChat_ = enabled;
            emit groupChatChanged();
        }
    }
    bool           isGroupChat() const { return groupChat_; }
    // Without a renderer, the theme is laid out from its description alone.
    // A renderer must outlive the rows it builds (see nativechatrenderer.h).
    void           setTheme(const NativeChatTheme &theme, bool plainQuotes = false, bool classicSelection = false);
    void           setReactionsEnabled(bool enabled);
    void           setTimestampMode(ChatTimestamp::Mode mode);
    ChatTimestamp::Mode timestampMode() const { return timestampMode_; }
    void setEncryptionNameResolver(std::function<QString(const QString &)> resolver)
    {
        encryptionNameResolver_ = std::move(resolver);
    }
    void           setAvatarResolver(std::function<QPixmap(const MessageView &)> resolver,
                                     std::function<QString()> localName = {});
    void           setNicknameColorResolver(std::function<QColor(const MessageView &)> resolver);
    void           refreshNicknameColors();
    void           refreshAvatars();
    QSet<QString>  visibleAvatarNicks() const;
    void           setMediaOpener(FileSharingDeviceOpener *opener);
    using MediaOpenHandler = std::function<void(const QImage &, const QString &, const QString &, qint64, bool)>;
    void           setMediaOpenHandler(MediaOpenHandler handler) { mediaOpenHandler_ = std::move(handler); }
    using MediaPlayerTransferHandler
        = std::function<bool(const QUrl &, QWidget *, std::function<bool()>, bool)>;
    void           setMediaPlayerTransferHandler(MediaPlayerTransferHandler handler)
    {
        mediaPlayerTransferHandler_ = std::move(handler);
    }
    void           setInformationalColor(const QColor &color);
    void           setBubbleColors(const QColor &incoming, const QColor &outgoing);
    void           setQuoteColor(const QColor &color);
    static QString displayTime(const QDateTime &when, const QDateTime &now = QDateTime::currentDateTime());
    static QString timestampText(const QDateTime &when, const NativeChatPartOptions &options,
                                 const QDateTime &now = QDateTime::currentDateTime(),
                                 ChatTimestamp::Mode fallback = ChatTimestamp::Mode::Relative);
    static QString fullTimestamp(const QDateTime &when);
    // Most recent actually visible incoming message requesting a read marker.
    QString takeVisibleMarkableIncomingId();
    void    restoreDisplayedIncoming(const QString &id, const QDateTime &time = {}, qint64 historyId = 0);
    bool applyDisplayedSync(const QStringList &ids);
    QPair<QString, QDateTime> displayedSyncPosition() const;
    QPair<QString, QDateTime> visibleDisplayedSyncPosition(const QDateTime &knownTime = {}) const;
    int unreadIncomingAlertCount() const;

    // Whole-message selection uses logical model keys, not materialized QWidget pointers.
    int  selectedMessageCount() const { return selectedKeys_.size(); }
    void selectMessageRange(int first, int last);
    void setMessageSelected(int index, bool selected);
    void copySelectedMessages();
    void deleteSelectedMessagesLocally();
    void retractSelectedMessages();
    void setModerationPermissionResolver(std::function<bool()> resolver) { moderationAllowed_ = std::move(resolver); }
    void refreshRetractionActions();
    void applyModeratedRetraction(const QString &roomStanzaId);
    // Copy selection from native message texts or code blocks when the composer
    // owns keyboard focus but has no selection of its own.
    bool copyCurrentTextSelection();
    void setScrollOnSend(bool enabled) { scrollOnSend_ = enabled; }
    void setAutoCopySelectedText(bool enabled) { autoCopySelectedText_ = enabled; }
    bool autoCopyTextSelection() const { return autoCopySelectedText_ && selectedKeys_.isEmpty(); }
    void cancelMessageSelection();
    void setFindBarOpen(bool open);
    void setLocalDeletionEnabled(bool enabled) { localDeletionEnabled_ = enabled; }
    void removeLocallyDeleted(const QList<qint64> &events, const QStringList &incomingIds,
                              const QStringList &outgoingIds);
    // Place the unread boundary after the last currently displayed row.
    void markUnreadBoundary();
    int  unreadIncomingCount() const { return unreadIncomingCount_; }
    bool hasUnreadTail() const { return unreadTailPending_; }
    // Recheck the displayed tail when the containing chat window becomes active.
    void refreshVisibleUnreadState();
    void toggleReaction(const QString &messageId, const QString &emoji);
    void setReactionRanking(std::function<QStringList()> names,
                            std::function<QPixmap(const QString &)> image,
                            std::function<void(const QString &)> record);

signals:
    void groupChatChanged();
    void plainQuotesChanged(bool enabled);
    void textSearchCompleted(bool found);
    void closeFindBarRequested();
    void historyPayloadUnavailable();
    void historyContextRequested(const MessageView &message);
    void unreadIncomingCountChanged(int count);
    void unreadTailChanged(bool pending);
    void contactMenuRequested(const QString &nick, const QPoint &globalPosition);
    void replyRequested(const ChatReply &reply);
    void quoteTextRequested(const QString &text);
    void forwardMessageRequested(const ForwardSelection &selection);
    void editMessageRequested(const QString &messageId, const QString &text);
    void deleteHistoryMessagesRequested(const QList<qint64> &eventIds);
    void deleteMessageLocallyRequested(qint64 historyId, const QString &clientId, bool local);
    void olderMessagesRequested();
    void newerMessagesRequested();
    void archiveRangeRequested(const MamHistorySource::Request &request);
    void archiveRangeCancelled();
    void archiveSeekUnavailable(const QString &reason);
    void paletteChanged();
    void nicknameClicked(const QString &nick);
    void avatarClicked(const QString &nick, bool local);
    void outgoingReactions(const QString &messageId, const QSet<QString> &reactions);
    void outgoingMessageRetraction(const QString &messageId);
    void moderatedRetractionRequested(const QString &roomStanzaId);
    void emojiChooserRequested(const QString &messageId, const QPoint &globalPosition);

public:
    bool    hoverHighlight() const { return isHoverHighlightEnabled(); }
    QColor  backgroundColor() const;
    QString backgroundImage() const { return backgroundImagePath_; }
    QString backgroundImageMode() const;
    void    setStyleHoverHighlight(bool enabled);
    // Classic message icons (direction, delivery, encryption) before the
    // time, for themes that put the header in the text.
    void    setMessageIconsEnabled(bool enabled);
    // The legacy text log's colours for the header of sent and received
    // messages in a conversation (not a group chat).
    void    setDirectionColors(const QColor &sent, const QColor &received);
    void    setStyleBackgroundColor(const QColor &color);
    void    setStyleBackgroundImage(const QString &path);
    void    setStyleBackgroundImageMode(const QString &mode);

protected:
    QWidget *createItemWidget(int index) override;
    QString  itemIdentity(const QWidget *widget) const override;
    int      indexOfItemIdentity(const QString &identity) const override;
    bool     isModelItemAvailable(int index) const override;
    bool     event(QEvent *event) override;
    bool     eventFilter(QObject *target, QEvent *event) override;
    void     resizeEvent(QResizeEvent *event) override;
    void     showEvent(QShowEvent *event) override;
    void     hideEvent(QHideEvent *event) override;
    void     changeEvent(QEvent *event) override;
    void     paintEvent(QPaintEvent *event) override;
    QColor   hoverHighlightOverlayColor() const override;
    bool animateWheelSteps() const override { return true; }

private:
    int estimatedItemHeight(int index) const;
    bool localDeletionEnabled_ = false;
    bool historyBrowserMode_ = false;
    bool historyContextEnabled_ = false;
    // Theme values, unless a style sheet overrides them.
    void                      applyLogLook();
    void                      refreshBackgroundImage();
    QPalette                  logPalette() const;
    std::optional<bool>       styleHoverHighlight_;
    QColor                    styleBackgroundColor_;
    QString                   styleBackgroundImage_;
    QString                   styleBackgroundImageMode_;
    QString                   backgroundImagePath_;
    QColor                    backgroundImageTint_;
    bool                      styleBackgroundRefreshPending_ = false;
    bool                      refreshingStyleBackground_ = false;
    QPixmap                   backgroundImage_;
    NativeChatTheme::ImageMode backgroundImageMode_ = NativeChatTheme::Tile;
    QPixmap                   scaledBackground_;
    bool                      reactionsEnabled_ = true;
    bool                      plainQuotes_ = false;
    bool                      classicSelection_ = false;
    bool                      messageIcons_ = true;
    QColor                    sentColor_;
    QColor                    receivedColor_;
    std::pair<QColor, QColor> inTextHeaderColors(const MessageView &message,
                                                 const NativeChatPartOptions &options) const;

    void requestOlderMessages(const char *gesture);
    void requestNewerMessages();
    void scheduleInitialHistoryFillCheck();
    qint64 estimatedMessagePixels() const;
    qreal estimatedAverageMessageHeight() const;
    void schedulePaletteRefresh();
    void refreshPalette();
    bool paletteRefreshPending_ = false;
    using Row                     = MamHistorySource::Row;
    QString             reactionTarget(const MessageView &) const;
    QString             reactionKey(const Row &) const;
    int                 legacyReactionTarget(const QString &messageId, const QDateTime &before) const;
    bool                canSendLegacyReaction(int index) const;
    QString             retractionTarget(const MessageView &) const;
    bool                applyProtocolEvent(const MessageView &);
    bool                isRetracted(const Row &) const;
    void                    showMessageActions(QFrame *row);
    void                    hideMessageActions();
    void                    positionMessageActions();
    void                    setQuickReactionsExpanded(bool expanded);
    void                    refreshQuickReactions();
    std::function<QStringList()> rankedReactionNames_;
    std::function<QPixmap(const QString &)> rankedReactionImage_;
    std::function<void(const QString &)> recordReactionUse_;
    QStringList quickReactionNames_;
    QString                 actionKey_;
    QFrame                 *messageActions_  = nullptr;
    QWidget                *quickReactions_  = nullptr;
    QPushButton            *chooseReaction_  = nullptr;
    QPushButton            *moreActions_     = nullptr;
    QMenu                  *messageMenu_     = nullptr;
    QTimer                 *actionHideTimer_ = nullptr;
    QTimer                 *quickHideTimer_  = nullptr;
    QPropertyAnimation     *quickAnimation_  = nullptr;
    QGraphicsOpacityEffect *actionsOpacity_  = nullptr;
    QPropertyAnimation     *actionsFade_     = nullptr;
    struct ReactionState {
        QSet<QString> emojis;
        QString nick;
        QDateTime time;
        bool local = false, spooled = false;
    };
    struct RetractionState {
        QString sender, nick, mucAuthor;
        bool local = false;
        bool operator==(const RetractionState &other) const
        {
            return local == other.local && sender == other.sender && nick == other.nick && mucAuthor == other.mucAuthor;
        }
    };
    QHash<QString, QHash<QString, ReactionState>> reactionEvents_;
    QHash<QString, QList<RetractionState>>        retractions_;
    QSet<QString>                                 receipts_;
    QHash<QString, QPair<bool, QString>>          security_; // message id -> (encrypted, protocol)
    // Stable row identity, not an index: prepending MAM pages shifts indices.
    QString                                       lastDisplayedRowKey_;
    QString                                       unreadBoundaryKey_;
    bool                                          unreadBoundaryAtStart_ = false; // Empty room before its first live message.
    QString                                       unreadReadProgressKey_; // Furthest viewed row after the boundary.
    QVector<int>                                  unreadIncomingPrefix_;
    bool                                          unreadCountsDirty_ = true;
    int                                           unreadIncomingCount_ = 0;
    bool                                          unreadTailPending_ = false;
    void                                          refreshUnreadEdgeBadge(bool synchronized = false);
    QString                                       displayedSyncKey_;
    QDateTime                                     displayedSyncTime_;
    QString                                       lastMarkedIncomingRowKey_;
    QDateTime                                     lastMarkedIncomingTime_;
    qint64                                        lastMarkedIncomingHistoryId_ = 0;
    QSet<QString>                                 unresolvedSentDisplayedIds_;
    QList<QString>                                unresolvedDisplayedIds_;
    int                                           displayedTargetIndex() const;
    void                                          resolveDisplayedMarkers();
    void                                          rememberDisplayedIncoming(int index);
    void                                          updateTimestamps(bool forcePreferenceChange = false);
    NativeChatMessageInfo                         messageInfo(const Row &entry) const;
    bool                                          startsNewDate(int index) const;
    void                                          updateAdjacentDateDivider(int index);
    // Fonts and colours of Psi's own parts, from the row's NativeChatPartOptions.
    void                                          applyPartStyle(QWidget *row, const MessageView &message);
    void                                          restyleRows();
    void                                          updateRowSelection(QFrame *row, bool selected);
    void                                          updateRowPalette(QFrame *row, bool selected);
    QString plainMessage(const Row &, bool forwarding = false) const;
    QString searchablePlainText(const Row &);
    QString copiedMessage(const Row &) const;
    QMenu *createMessageContextMenu(const QString &key, QWidget *target, const QPoint &globalPosition);
    QMenu *createSelectionContextMenu();
    bool canDeleteMessageLocally(const Row &row) const;
    bool canDeleteSelectedMessagesLocally() const;
    bool canRetractMessage(const Row &row) const;
    bool canRetractSelectedMessages() const;
    void retractMessage(const QString &key);
    std::function<bool()> moderationAllowed_;
    QSet<QString> moderatedRetractions_;
    int  replyTargetIndex(const ChatReply &) const;
    bool resolveReply(const ChatReply &, QString &author, QString &html, QDateTime &when) const;
    void navigateToReply(const ChatReply &);
    void showReply(MessagePreview *preview, const ChatReply &reply) const;
    // A message's text as its row shows it, as rich text.
    QString richMessage(const Row &row) const;
    void refreshReplyPreviews(bool force = false);
    void                                          setHoveredRow(QFrame *row);
    void                                          setHoveredNoticeTimestamp(QFrame *row);
    QPointer<QFrame>                              hoveredNoticeTimestampRow_;
    QColor                                        informationalColor_;
    QColor                                        incomingFill_, outgoingFill_;
    QColor                                        quoteColor_;
    void                                          updateAvatar(QLabel *label, const MessageView &message);
    NativeChatTheme                               theme_;
    const NativeChatMessageRenderer              *renderer_ = nullptr;
    std::shared_ptr<const NativeChatMessageRenderer> ownedRenderer_;
    // Rows remember the generation that built them; only those of the current
    // renderer are passed back to it.
    quint64                                       rendererGeneration_ = 0;
    bool                                          groupChat_   = false;
    ChatTimestamp::Mode                           timestampMode_ = ChatTimestamp::Mode::Relative;
    FileSharingDeviceOpener                      *mediaOpener_ = nullptr;
    MediaOpenHandler                              mediaOpenHandler_;
    MediaPlayerTransferHandler                    mediaPlayerTransferHandler_;
    void openMediaViewer(const QImage &image, const QString &name, const QString &sourceId);
    // Keep opened temporary attachments on disk for the lifetime of this chat.
    QList<std::shared_ptr<QTemporaryDir>>         openedTemporaryFiles_;
    std::function<QString(const QString &)>       encryptionNameResolver_;
    std::function<QPixmap(const MessageView &)>   avatarResolver_;
    std::function<QString()>                      localAvatarName_;
    std::function<QColor(const MessageView &)>    nicknameColorResolver_;
    int                                           indexOfKey(const QString &key) const;
    void                                          refreshSelection();
    void                                          positionSelectionToolbar();
    QFrame                                       *eventRow(QObject *target) const;

    MamHistorySource historySource_;
    QList<LiveDraft> liveDrafts_;
    // Live drafts occupy a transient tail beyond the history source.
    int draftVisualIndex(int draft) const;
    QList<Row>      &items_ = historySource_.rows_;
    QWidget         *rowWidget(int knownIndex) const;
    bool             updateDragSelection(const QPoint &viewportPos);
    void             finishDragSelection();
    QVector<int>     materializedRows() const;
    Range            knownVisibleRange() const;
    void             replaceRow(int knownIndex);
    void insertHistoryRows(int at, int count, InsertViewportPolicy policy = InsertViewportPolicy::PreserveIntent);
    void removeHistoryRows(int at, int count);
    void syncSourceLayout(bool enableVirtual = false);
    void requestArchiveRange(int first, int last, RequestReason, quint64 generation);
    void trackResidentPayload(const Row &row);
    void schedulePayloadTrim();
    void trimHistoryPayloads();
    void restorePayloadBatch(const QStringList &keys, std::function<void(bool)> finished);
    struct SelectionCopy {
        QStringList keys;
        QString text;
        quint64 generation = 0, selectionRevision = 0;
        int offset = 0;

        void append(const QString &message)
        {
            if (offset++)
                text += QLatin1Char('\n');
            text += message;
        }
    };
    void finishSelectionCopy(const SelectionCopy &copy);
    void continueSelectionCopy(const std::shared_ptr<SelectionCopy> &copy);
    quint64 selectionRevision_ = 0;
    bool requestEvictedRange(int first, int last);
    PayloadLoader payloadLoader_;
    bool payloadTrimPending_ = false;
    bool payloadRangePending_ = false;
    bool restoringSelection_ = false;
    bool replyPayloadPending_ = false;
    void requestVisibleReplyPayloads();
    QSet<QString> payloadPins_;
    QSet<QString> failedPayloadKeys_;
    QSet<QString> trimmablePayloads_;
    QMultiHash<QString, int> messageIdRows_;
    void indexHistoryRow(int at);
    void rebuildMessageIdIndex();
    struct PayloadSearch {
        QStringList keys;
        QString text;
        int step = 0, resume = -1;
        bool backward = false, caseSensitive = false;
        quint64 serial = 0;
    };
    bool continuePayloadSearch(const std::shared_ptr<PayloadSearch> &scan);
    bool payloadSearchInFlight_ = false;
    std::shared_ptr<PayloadSearch> deferredPayloadSearch_;
    quint64 payloadSearchSerial_ = 0;
    bool rangeDemandAllowed_ = false;
    bool archiveRangeActive_ = false, archiveRangePaused_ = false;
    MamHistorySource::Request               activeArchiveRange_;
    quint64                                 archiveIntentSerial_ = 0, activeArchiveIntent_ = 0;
    quint64                                 edgeScrollIntent_ = 0;
    QSet<QString>                           archiveNavigationKeys_;
    qint64                                  archiveNavigationPixels_ = 0, archiveNavigationGoal_ = 0;
    QVector<QPair<int, int>>                archiveRangeWaiters_;
    // Supplemental estimates only. LongListWidget owns active geometry.
    static constexpr int MeasuredHeightCacheLimit = 512;
    mutable QCache<QString, QPair<int, int>> measuredMessageHeights_ { MeasuredHeightCacheLimit };
    bool hasHistoryKey(const QString &key) const;
    QHash<QString, QString> sourceAliases_; // EDB/MAM source key -> stable row key
    bool                    sameSender(const MessageView &a, const MessageView &b) const;
    bool                    canMergeDelivery(const Row &row, const MessageView &incoming) const;
    Row                     newRow(const QString &key, const MessageView &message);
    int                     findRelatedMessage(const MessageView &incoming, bool allowHistory) const;
    quint64                 mergeMessage(int index, const MessageView &incoming, const QString &sourceKey = {});
    void                    coalesceRevisionRows();
    bool                    historyLoading_   = false;
    bool                    historyExhausted_ = false;
    bool                    newerHistoryExhausted_ = true;
    bool                    historyRequestPending_ = false;
    quint64                 historyRequestSerial_ = 0;
    bool                    initialFillEligible_ = false;
    bool                    initialFillFinished_ = false;
    bool                    initialFillCheckPending_ = false;
    qint64                                  historyFillTargetPixels_ = -1;
    bool                                    historyFillPaused_       = false;
    bool                                    historyFillReady_        = false;
    // Opening a chat always starts at the live tail, even while Qt measures
    // new rows or MAM/EDB prepends history. A real user scroll takes ownership.
    bool    followingInitialTail_ = true;
    quint64 generatedKey_         = 0;
    quint64 historyGeneration_ = 0;
    quint64 payloadRevisionSerial_ = 0;
    int deliveryIndex(quint64 generation, const QString &key, quint64 payloadRevision) const;
    QHash<quint64, std::function<bool()>> sendRetries_;

    // Derived, discardable text; budget includes a fixed per-entry charge
    // so even empty strings cannot produce an unbounded key cache.
    static constexpr int SearchCacheBudget = 2 * 1024 * 1024;
    static constexpr int SearchCacheEntryCharge = 128;
    QCache<QString, QString> searchPlainTextCache_ { SearchCacheBudget };
    friend class MamChatWidgetTest;
    QString searchText_;
    QString searchKey_;
    int     searchMatchStart_ = -1;
    int     searchMatchEnd_   = -1;
    int     searchOrdinal_    = 0;
    bool    searchCaseSensitive_ = false;
    void updateTextSearchHighlight(int index, QWidget *row);

    // Only the two ends of a Classic text drag can be partial. Keep their
    // offsets and excerpts independent of the lifetime of virtualized rows.
    struct TextEdge {
        int start = 0, end = 0;
        quint64 revision = 0;
        QString text;
    };
    QHash<QString, TextEdge> textEdges_;
    int pressedTextPosition_ = -1;
    void selectRange(int first, int last, QHash<QString, TextEdge> edges);
    QSet<QString> selectedKeys_;
    QString       selectionAnchorKey_;
    QString       pressedKey_;
    bool          mousePressed_        = false;
    bool          selectingByDrag_     = false;
    bool          swallowMouseRelease_ = false;
    bool          scrollOnSend_         = false;
    bool          autoCopySelectedText_ = false;
    QPointer<ChatMessageText> pressedImageBody_;
    QPoint                  pressedImagePoint_;
    QFrame       *selectionToolbar_    = nullptr;
    QLabel       *selectionCountLabel_ = nullptr;
    QTimer       *timestampTimer_      = nullptr;

    class EscapeFilter;
    bool findBarOpen_ = false;
    std::unique_ptr<EscapeFilter> escapeFilter_;
    void updateEscapeFilter();
};
