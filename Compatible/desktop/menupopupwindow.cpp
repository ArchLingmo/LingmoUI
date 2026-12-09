/*
 * Copyright (C) 2021 LingmoOS Team.
 *
 * Author:     lingmo <lingmo@lingmo.org>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "menupopupwindow.h"
#include <QGuiApplication>
#include <QDebug>
#include <QKeyEvent>
#include <QQuickItem>
#include <QQuickRenderControl>
#include <QScreen>
#include <QTimer>

#ifdef HAVE_LAYERSHELLQT
#include "../platforms/linux/layershell.h"
#include <LayerShellQt/Window>
#endif

namespace {

// The window of this app that last got a press: what QtWayland parents a
// popup to when it has no transient parent. A DesktopMenu { } usually has
// none, and a dock or panel never takes focus, so this is how we learn which
// window the menu was opened from.
class LastInputTracker : public QObject {
public:
    static LastInputTracker* self()
    {
        static LastInputTracker* tracker = [] {
            auto* t = new LastInputTracker;
            qApp->installEventFilter(t);
            return t;
        }();
        return tracker;
    }

    QPointer<QWindow> window;
    QPoint localPos; // of the last press in window

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::TouchBegin:
        case QEvent::KeyPress:
            if (auto* w = qobject_cast<QWindow*>(watched)) {
                if (!qobject_cast<MenuPopupWindow*>(w)) {
                    window = w;
                    if (event->type() == QEvent::MouseButtonPress)
                        localPos = static_cast<QMouseEvent*>(event)->position().toPoint();
                    else if (event->type() == QEvent::TouchBegin
                        && !static_cast<QTouchEvent*>(event)->points().isEmpty())
                        localPos = static_cast<QTouchEvent*>(event)->points().first().position().toPoint();
                }
            }
            break;
        default:
            break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    LastInputTracker()
        : QObject(qApp)
    {
    }
};

bool isWayland()
{
    return QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
}

#ifdef HAVE_LAYERSHELLQT
// Where the compositor put a layer-shell window. Qt can't know (a layer surface
// has no global position on Wayland; its geometry() keeps 0,0 or whatever was
// asked), so work it out from the anchors and margins, as the compositor does.
// Returns false for a window that isn't a layer surface.
bool layerOrigin(QWindow* w, QPoint* origin)
{
    auto* ls = w->findChild<LayerShellQt::Window*>(QString(), Qt::FindDirectChildrenOnly);
    if (!ls || !w->screen())
        return false;
    using LS = LayerShellQt::Window;
    const QRect s = w->screen()->geometry();
    const QMargins m = ls->margins();
    const LS::Anchors a = ls->anchors();
    const QSize size = w->size();

    auto place = [](bool lo, bool hi, int start, int length, int mlo, int mhi, int extent) {
        if (lo && !hi)
            return start + mlo;
        if (hi && !lo)
            return start + length - mhi - extent;
        if (lo && hi)
            return start + mlo + (length - mlo - mhi - extent) / 2;
        return start + (length - extent) / 2;
    };
    origin->setX(place(a & LS::AnchorLeft, a & LS::AnchorRight, s.x(), s.width(),
        m.left(), m.right(), size.width()));
    origin->setY(place(a & LS::AnchorTop, a & LS::AnchorBottom, s.y(), s.height(),
        m.top(), m.bottom(), size.height()));
    return true;
}
#endif

} // namespace

MenuPopupWindow::MenuPopupWindow(QQuickWindow* parent)
    : QQuickWindow(parent)
    , m_parentItem(0)
    , m_contentItem(0)
    , m_mouseMoved(false)
    , m_dismissed(false)
{
    setFlags(Qt::Popup);
    setColor(Qt::transparent);
    if (isWayland())
        LastInputTracker::self();
    connect(qApp, SIGNAL(applicationStateChanged(Qt::ApplicationState)), this,
        SLOT(applicationStateChanged(Qt::ApplicationState)));
}

void MenuPopupWindow::applicationStateChanged(Qt::ApplicationState state)
{
    if (state != Qt::ApplicationActive)
        dismissPopup();
}

void MenuPopupWindow::show()
{
    QPoint pos = QCursor::pos();
    const int margin = 6;
    int w = m_contentItem->implicitWidth();
    int h = m_contentItem->implicitHeight() + 16;
    int posx = pos.x();
    int posy = pos.y();

    QWindow* host = hostWindow();
    QWindow* pw = host ? host : this;

#ifdef HAVE_LAYERSHELLQT
    // Wayland: QCursor::pos() is only the pointer within a layer-shell host (a
    // dock, a panel), whose place on screen Qt doesn't know; add that place
    QPoint origin;
    if (isWayland() && host && !qobject_cast<MenuPopupWindow*>(host) && layerOrigin(host, &origin)) {
        auto* tracker = LastInputTracker::self();
        const QPoint local = tracker->window == host ? tracker->localPos
                                                     : pos - host->position();
        pos = origin + local;
        posx = pos.x();
        posy = pos.y();
    }
#endif

    // the screen under the pointer: a menu without a parent window (from the Island, a
    // tray icon) must open where it was asked for, not on the primary screen
    QScreen *screen = QGuiApplication::screenAt(pos);
    if (!screen)
        screen = pw->screen();
    if (screen != this->screen())
        setScreen(screen);
    QRect g = screen->availableGeometry();

    if (posx + w > g.right()) {
        if (qobject_cast<MenuPopupWindow*>(transientParent())) {
            // reposition submenu window on the parent menu's left side
            int submenuOverlap = pw->x() + pw->width() - posx;
            posx -= pw->width() + w - 2 * submenuOverlap;
        } else {
            posx = g.right() - w - margin;
        }
    } else {
        posx = qMax(posx, g.left() + margin);
    }

    m_mouseMoved = false;
    m_dismissed = false;

    posy = qBound(g.top(), posy, g.bottom() - h - margin);

    if (!m_layerMode && !isVisible())
        setupLayerSurface(host);

    setGeometry(posx, posy, w, h);

    m_wasActive = false;
    QQuickWindow::show();

    if (m_layerMode) {
        // No grabs on a layer surface: closed by Escape, losing focus, or a
        // press on another window of this app (see eventFilter)
        requestActivate();
        return;
    }

    setMouseGrabEnabled(true);
    setKeyboardGrabEnabled(true);

    // Last resort: a popup the compositor never maps would keep the grab and
    // leave its host deaf to input; let it go
    QTimer::singleShot(1500, this, [this] {
        if (isVisible() && !isExposed() && !m_dismissed) {
            qWarning() << "MenuPopupWindow: menu never got mapped, closing it";
            dismissPopup();
        }
    });
}

QWindow* MenuPopupWindow::hostWindow() const
{
    if (QWindow* w = transientParent())
        return w;
    if (m_parentItem && m_parentItem->window())
        return m_parentItem->window();
    // DesktopMenu { } declared inside an item: its QObject parent leads to it
    for (QObject* o = parent(); o; o = o->parent()) {
        if (auto* item = qobject_cast<QQuickItem*>(o)) {
            if (item->window())
                return item->window();
        }
        if (auto* win = qobject_cast<QWindow*>(o))
            return win;
    }
    if (QWindow* last = LastInputTracker::self()->window)
        return last;
    QWindow* focus = QGuiApplication::focusWindow();
    return focus != this ? focus : nullptr;
}

void MenuPopupWindow::setupLayerSurface(QWindow* host)
{
#ifdef HAVE_LAYERSHELLQT
    if (!LayerShell::supported())
        return;
    // A host that is a normal window takes a normal xdg_popup. Without a host
    // that popup can't be created at all on Wayland, and a layer-shell host
    // can't take one: both get a layer surface. (LayerShellQt::Window::get()
    // makes the role object a child of its window.)
    if (host && !host->findChild<LayerShellQt::Window*>(QString(), Qt::FindDirectChildrenOnly))
        return;

    m_layerMode = true;
    if (handle())
        destroy();
    setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setTransientParent(nullptr);

    auto* layer = LayerShell::qmlAttachedProperties(this);
    layer->setScope(QStringLiteral("lingmo-menu"));
    layer->setLayer(LayerShell::LayerOverlay);
    layer->setKeyboardInteractivity(LayerShell::KeyboardOnDemand);
    layer->setActivateOnShow(true);
    layer->setPositionFromWindow(true);

    connect(this, &QWindow::activeChanged, this, &MenuPopupWindow::layerActiveChanged);
    qApp->installEventFilter(this);
#else
    Q_UNUSED(host)
#endif
}

void MenuPopupWindow::layerActiveChanged()
{
    if (isActive()) {
        m_wasActive = true;
        return;
    }
    if (!m_wasActive || !isVisible() || m_dismissed)
        return;
    // Focus went to one of our submenus: stay open
    if (auto* sub = qobject_cast<MenuPopupWindow*>(QGuiApplication::focusWindow())) {
        if (sub->hostWindow() == this)
            return;
    }
    dismissPopup();
}

bool MenuPopupWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (m_layerMode && isVisible() && !m_dismissed
        && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::TouchBegin)) {
        auto* w = qobject_cast<QWindow*>(watched);
        if (w && w != this && !qobject_cast<MenuPopupWindow*>(w))
            dismissPopup();
    }
    return QQuickWindow::eventFilter(watched, event);
}

void MenuPopupWindow::setParentItem(QQuickItem* item)
{
    m_parentItem = item;
    if (m_parentItem)
        setTransientParent(m_parentItem->window());
}

void MenuPopupWindow::setPopupContentItem(QQuickItem* contentItem)
{
    if (!contentItem)
        return;

    contentItem->setParentItem(this->contentItem());
    m_contentItem = contentItem;

    connect(contentItem, &QQuickItem::implicitWidthChanged, this,
        &MenuPopupWindow::updateGeometry);
    connect(contentItem, &QQuickItem::implicitHeightChanged, this,
        &MenuPopupWindow::updateGeometry);
}

void MenuPopupWindow::dismissPopup()
{
    m_dismissed = true;
    emit popupDismissed();
    // Let go of the grabs taken in show() before hiding: on Wayland a hidden
    // popup that still holds the mouse grab keeps the pointer, and the window
    // that opened the menu stops getting clicks (keyboard still works)
    if (!m_layerMode) {
        setMouseGrabEnabled(false);
        setKeyboardGrabEnabled(false);
    }
    hide();
}

void MenuPopupWindow::updateGeometry()
{
    int w = m_contentItem->implicitWidth();
    int h = m_contentItem->implicitHeight() + 16;
    int posx = geometry().x();
    int posy = geometry().y();

    setGeometry(posx, posy, w, h);
}

void MenuPopupWindow::mouseMoveEvent(QMouseEvent* e)
{
    m_mouseMoved = true;

    QQuickWindow::mouseMoveEvent(e);
}

void MenuPopupWindow::mousePressEvent(QMouseEvent* e)
{
    QRect rect = QRect(QPoint(), size());
    if (rect.contains(e->pos())) {
        QQuickWindow::mousePressEvent(e);
    } else {
        dismissPopup();
    }
}

void MenuPopupWindow::mouseReleaseEvent(QMouseEvent* e)
{
    QRect rect = QRect(QPoint(), size());
    if (rect.contains(e->pos())) {
        if (m_mouseMoved) {
            QMouseEvent pe = QMouseEvent(QEvent::MouseButtonPress, e->pos(), e->globalPosition(),
                e->button(), e->buttons(), e->modifiers());
            QQuickWindow::mousePressEvent(&pe);
            if (!m_dismissed && e->button() != Qt::RightButton) {
                dismissPopup();
                QQuickWindow::mouseReleaseEvent(e);
            }
        }
        m_mouseMoved = true;
    }

    // QQuickWindow::mouseReleaseEvent(e);
    // dismissPopup();
}

bool MenuPopupWindow::event(QEvent* event)
{
    if (event->type() == QEvent::KeyPress
        && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape && isVisible()) {
        dismissPopup();
        return true;
    }

    // QTBUG-45079
    // This is a workaround for popup menu not being closed when using touch
    // input. Currently mouse synthesized events are not created for touch events
    // which are outside the qquickwindow.

    if (event->type() == QEvent::TouchBegin && !qobject_cast<MenuPopupWindow*>(transientParent())) {
        QRect rect = QRect(QPoint(), size());
        QTouchEvent* touch = static_cast<QTouchEvent*>(event);
        QTouchEvent::TouchPoint point = touch->points().first();
        if ((point.state() == QEventPoint::State::Pressed) && !rect.contains(point.position().toPoint())) {
            // first default handling
            bool result = QQuickWindow::event(event);
            // now specific broken case
            if (!m_dismissed)
                dismissPopup();
            return result;
        }
    }

    return QQuickWindow::event(event);
}
