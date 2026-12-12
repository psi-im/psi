#include "wintrayicon.h"

#include "psitiplabel.h"
#include "psitooltip.h"

#include <QApplication>
#include <QCursor>
#include <QElapsedTimer>
#include <QImage>
#include <QMenu>
#include <QPointer>
#include <QScreen>
#include <QStyleHints>
#include <QByteArray>
#include <QTimer>
#include <QToolTip>

#include <qt_windows.h>
#include <shellapi.h>
#include <windowsx.h>
#include <cstring>

namespace {
constexpr UINT callbackMessage = WM_APP + 42;
constexpr UINT iconId = 1;
constexpr wchar_t windowClass[] = L"PsiRichTrayIconWindow";

HICON createIcon(const QIcon &icon)
{
    const QSize requested(GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON));
    const QImage image = icon.pixmap(requested).toImage().convertToFormat(QImage::Format_ARGB32);
    if (image.isNull())
        return nullptr;
    BITMAPINFO info {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = image.width();
    info.bmiHeader.biHeight = -image.height();
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *pixels = nullptr;
    HBITMAP color = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!color)
        return nullptr;
    const int stride = image.width() * 4;
    for (int y = 0; y < image.height(); ++y)
        std::memcpy(static_cast<char *>(pixels) + y * stride, image.constScanLine(y), stride);

    // A monochrome AND mask is still required by CreateIconIndirect.
    const int maskStride = ((image.width() + 15) / 16) * 2;
    QByteArray maskBits(maskStride * image.height(), '\0');
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(image.pixel(x, y)) == 0)
                maskBits[y * maskStride + x / 8] = char(
                    static_cast<unsigned char>(maskBits.at(y * maskStride + x / 8)) | (0x80 >> (x % 8)));
        }
    }
    HBITMAP mask = CreateBitmap(image.width(), image.height(), 1, 1, maskBits.constData());
    ICONINFO iconInfo {};
    iconInfo.fIcon = TRUE;
    iconInfo.hbmColor = color;
    iconInfo.hbmMask = mask;
    HICON result = mask ? CreateIconIndirect(&iconInfo) : nullptr;
    if (mask)
        DeleteObject(mask);
    DeleteObject(color);
    return result;
}

// Convert native keyboard menu coordinates using the monitor's own scale.
// Pointer-driven positioning uses QCursor::pos() directly.
QPoint logicalPoint(POINT p)
{
    MONITORINFOEXW monitor {};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST),
                        reinterpret_cast<MONITORINFO *>(&monitor))) {
        const QString device = QString::fromWCharArray(monitor.szDevice);
        for (auto *screen : QGuiApplication::screens()) {
            if (screen->name().compare(device, Qt::CaseInsensitive) == 0) {
                const qreal scale = screen->devicePixelRatio();
                return screen->geometry().topLeft()
                    + QPoint(qRound((p.x - monitor.rcMonitor.left) / scale),
                             qRound((p.y - monitor.rcMonitor.top) / scale));
            }
        }
    }
    return QCursor::pos();
}
}

class WinTrayIcon::Private {
public:
    explicit Private(WinTrayIcon *owner) : q(owner)
    {
        taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        WNDCLASSW wc {};
        wc.lpfnWndProc = &Private::windowProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = windowClass;
        if (RegisterClassW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
            // A hidden top-level window, not HWND_MESSAGE: Explorer broadcasts
            // TaskbarCreated only to top-level windows.
            hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, windowClass, L"Psi tray", WS_POPUP,
                                   0, 0, 0, 0, nullptr, nullptr, wc.hInstance, this);
        }
        if (hwnd && taskbarCreated)
            ChangeWindowMessageFilterEx(hwnd, taskbarCreated, MSGFLT_ALLOW, nullptr);
        hoverTimer.setInterval(100);
        QObject::connect(&hoverTimer, &QTimer::timeout, q, [this] {
            if (!cursorOverIcon()) {
                closeTip();
            } else if (!tip && hoverElapsed.elapsed() >= QApplication::styleHints()->mousePressAndHoldInterval()) {
                openTip();
            }
        });
        retryTimer.setInterval(2000);
        QObject::connect(&retryTimer, &QTimer::timeout, q, [this] { add(); });
    }

    ~Private()
    {
        hide();
        if (hwnd)
            DestroyWindow(hwnd);
        if (nativeIcon)
            DestroyIcon(nativeIcon);
    }

    NOTIFYICONDATAW data() const
    {
        NOTIFYICONDATAW n {};
        n.cbSize = sizeof(n);
        n.hWnd = hwnd;
        n.uID = iconId;
        return n;
    }

    void add()
    {
        if (!wanted || !hwnd || registered)
            return;
        if (!nativeIcon)
            nativeIcon = createIcon(icon);
        if (!nativeIcon) {
            retryTimer.start();
            return;
        }
        auto n = data();
        // Deliberately empty native tip: some Win11 builds display the
        // standard tip despite omission of NIF_SHOWTIP.
        n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        n.hIcon = nativeIcon;
        n.uCallbackMessage = callbackMessage;
        registered = Shell_NotifyIconW(NIM_ADD, &n);
        if (registered) {
            n.uVersion = NOTIFYICON_VERSION_4;
            version4 = Shell_NotifyIconW(NIM_SETVERSION, &n);
            retryTimer.stop();
        } else if (!retryTimer.isActive()) {
            retryTimer.start();
        }
    }

    void hide()
    {
        wanted = false;
        retryTimer.stop();
        closeTip();
        if (registered) {
            auto n = data();
            Shell_NotifyIconW(NIM_DELETE, &n);
        }
        registered = false;
        ignoreNextSelect = false;
    }

    void refreshIcon()
    {
        HICON next = createIcon(icon);
        if (!next)
            return;
        HICON previous = nativeIcon;
        nativeIcon = next;
        if (registered) {
            auto n = data();
            n.uFlags = NIF_ICON;
            n.hIcon = nativeIcon;
            if (!Shell_NotifyIconW(NIM_MODIFY, &n)) {
                registered = false;
                closeTip();
                add();
            }
        } else {
            add();
        }
        if (previous)
            DestroyIcon(previous);
    }

    bool iconRect(RECT &rect) const
    {
        NOTIFYICONIDENTIFIER id {};
        id.cbSize = sizeof(id);
        id.hWnd = hwnd;
        id.uID = iconId;
        return registered && SUCCEEDED(Shell_NotifyIconGetRect(&id, &rect));
    }

    bool cursorOverIcon() const
    {
        RECT rect {};
        POINT cursor {};
        return iconRect(rect) && GetCursorPos(&cursor) && PtInRect(&rect, cursor);
    }

    void beginHover()
    {
        if (!registered || text.isEmpty() || (menu && menu->isVisible()))
            return;
        if (!hoverTimer.isActive()) {
            hoverElapsed.start();
            hoverTimer.start();
        }
    }

    void openTip()
    {
        if (text.isEmpty() || (menu && menu->isVisible()) || !cursorOverIcon()) {
            closeTip();
            return;
        }
        if (!tip) {
            tip.reset(new PsiTipLabel(nullptr, false));
            tip->setFont(QToolTip::font());
            tip->setWindowFlags(Qt::ToolTip | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput);
            tip->setAttribute(Qt::WA_ShowWithoutActivating);
            tip->setAttribute(Qt::WA_TransparentForMouseEvents);
            tip->init(text);
        } else {
            tip->setText(text);
        }
        const QPoint pos = QCursor::pos();
        auto *screen = QGuiApplication::screenAt(pos);
        if (!screen)
            screen = QGuiApplication::primaryScreen();
        QSize size = tip->sizeHint();
        if (screen)
            size = size.boundedTo(screen->availableGeometry().size());
        tip->resize(size);
        QPoint anchor = ToolTipPosition(pos, nullptr).calculateTipPosition(tip.get());
        if (screen) {
            const QRect area = screen->availableGeometry();
            anchor.setX(qBound(area.left(), anchor.x(), area.right() - size.width() + 1));
            anchor.setY(qBound(area.top(), anchor.y(), area.bottom() - size.height() + 1));
        }
        tip->move(anchor);
        tip->show();
        tip->update();
    }

    void closeTip()
    {
        hoverTimer.stop();
        tip.reset();
    }

    void contextMenu(WPARAM coordinates)
    {
        closeTip();
        if (!menu)
            return;
        QPoint pos = QCursor::pos();
        // Keyboard invocation can occur with the pointer far from the icon.
        if (!cursorOverIcon()) {
            RECT rect {};
            if (iconRect(rect))
                pos = logicalPoint(POINT { rect.left, rect.top });
            else if (version4)
                pos = logicalPoint(POINT { GET_X_LPARAM(coordinates), GET_Y_LPARAM(coordinates) });
        }
        SetForegroundWindow(hwnd);
        menu->popup(pos);
    }

    void callback(WPARAM wParam, LPARAM lParam)
    {
        if (!registered)
            return;
        if (version4 && HIWORD(lParam) != iconId)
            return;
        const UINT event = version4 ? LOWORD(lParam) : static_cast<UINT>(lParam);
        switch (event) {
        case WM_MOUSEMOVE:
            beginHover();
            break;
        case NIN_POPUPOPEN:
            beginHover();
            openTip();
            break;
        case NIN_POPUPCLOSE:
            closeTip();
            break;
        case NIN_SELECT:
        case NIN_KEYSELECT:
        case WM_LBUTTONUP:
            if (version4 && event == WM_LBUTTONUP)
                break; // NIN_SELECT is the v4 activation.
            closeTip();
            if (ignoreNextSelect)
                ignoreNextSelect = false;
            else
                emit q->activated(QSystemTrayIcon::Trigger);
            break;
        case WM_LBUTTONDBLCLK:
            closeTip();
            ignoreNextSelect = true;
            emit q->activated(QSystemTrayIcon::DoubleClick);
            break;
        case WM_MBUTTONUP:
            closeTip();
            emit q->activated(QSystemTrayIcon::MiddleClick);
            break;
        case WM_RBUTTONUP:
            if (version4)
                break;
            contextMenu(wParam);
            break;
        case WM_CONTEXTMENU:
            if (version4)
                contextMenu(wParam);
            break;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
            closeTip();
            break;
        default:
            break;
        }
    }

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_NCCREATE) {
            auto *create = reinterpret_cast<CREATESTRUCTW *>(lParam);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto *self = reinterpret_cast<Private *>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCDESTROY) {
            SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        } else if (self && message == callbackMessage) {
            self->callback(wParam, lParam);
            return 0;
        } else if (self && self->taskbarCreated && message == self->taskbarCreated) {
            self->registered = false;
            self->ignoreNextSelect = false;
            self->closeTip();
            self->refreshIcon();
            return 0;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }

    WinTrayIcon *q;
    HWND hwnd = nullptr;
    UINT taskbarCreated = 0;
    HICON nativeIcon = nullptr;
    bool wanted = false;
    bool registered = false;
    bool version4 = false;
    bool ignoreNextSelect = false;
    QIcon icon;
    QString text;
    QPointer<QMenu> menu;
    QMetaObject::Connection menuClosed;
    std::unique_ptr<PsiTipLabel> tip;
    QTimer hoverTimer;
    QTimer retryTimer;
    QElapsedTimer hoverElapsed;
};

WinTrayIcon::WinTrayIcon(QObject *parent) : QObject(parent), d(new Private(this)) { }
WinTrayIcon::~WinTrayIcon() = default;

bool WinTrayIcon::isValid() const { return d->hwnd != nullptr; }

void WinTrayIcon::setIcon(const QIcon &icon)
{
    d->icon = icon;
    d->refreshIcon();
}

void WinTrayIcon::setContextMenu(QMenu *menu)
{
    QObject::disconnect(d->menuClosed);
    d->menu = menu;
    if (menu) {
        d->menuClosed = connect(menu, &QMenu::aboutToHide, this, [this] {
            if (d->registered) {
                auto n = d->data();
                Shell_NotifyIconW(NIM_SETFOCUS, &n);
            }
        });
    }
}

void WinTrayIcon::setToolTip(const QString &plain, const QString &rich)
{
    QString text = rich;
    if (text.isEmpty() && !plain.isEmpty())
        text = QStringLiteral("<qt>") + plain.toHtmlEscaped().replace('\n', QStringLiteral("<br>"))
            + QStringLiteral("</qt>");
    if (d->text == text)
        return;
    d->text = text;
    if (d->tip)
        d->openTip();
}

void WinTrayIcon::show()
{
    d->wanted = true;
    d->add();
}

void WinTrayIcon::hide() { d->hide(); }
