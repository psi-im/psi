/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "iris/xmpp_htmlelement.h"

#include <QString>
#include <functional>

using ChatMessageFilter = std::function<void(QString &, QDomElement &)>;

struct ChatMessageContent {
    QString body;
    QString html;
    bool renderHtml = false;
    bool changedByFilter = false;
};

// Live delivery and history replay must use the same presentation rules.
inline ChatMessageContent prepareChatMessageContent(const QString &body, XMPP::HTMLElement html,
                                                    bool renderHtml, const ChatMessageFilter &filter = {})
{
    ChatMessageContent result;
    result.body = body;
    const auto serialize = [&html] {
        return html.body().isNull() ? QString() : html.toString(QStringLiteral("span"));
    };
    if (filter) {
        const auto originalHtml = serialize();
        auto element = html.body();
        filter(result.body, element);
        // Preserve the existing plugin contract: a null result does not
        // replace the original element.
        if (!element.isNull())
            html.setBody(element);
        result.html = serialize();
        result.changedByFilter = result.body != body || result.html != originalHtml;
    }
    result.renderHtml = renderHtml && !html.body().firstChild().isNull();
    if (result.renderHtml && !filter)
        result.html = serialize();
    return result;
}
