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

#ifndef MENUPOPUPWINDOW_H
#define MENUPOPUPWINDOW_H

#include <QPointer>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>

class MenuPopupWindow : public QQuickWindow {
    Q_OBJECT
    Q_PROPERTY(QQuickItem* popupContentItem READ popupContentItem WRITE setPopupContentItem)
    Q_CLASSINFO("DefaultProperty", "popupContentItem")
    Q_PROPERTY(QQuickItem* parentItem READ parentItem WRITE setParentItem)
    QML_NAMED_ELEMENT(MenuPopupWindow)

public:
    MenuPopupWindow(QQuickWindow* parent = nullptr);

    QQuickItem* popupContentItem() const { return m_contentItem; }
    void setPopupContentItem(QQuickItem* popupContentItem);

    QQuickItem* parentItem() const { return m_parentItem; }
    virtual void setParentItem(QQuickItem*);

public slots:
    Q_INVOKABLE void show();
    Q_INVOKABLE void dismissPopup();
    Q_INVOKABLE void updateGeometry();

signals:
    void popupDismissed();
    void geometryChanged();

protected:
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    bool event(QEvent*) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

protected slots:
    void applicationStateChanged(Qt::ApplicationState state);

private:
    // The window the menu was opened from (transient parent, parent item's
    // window, the QML item it is declared in, or the focused window)
    QWindow* hostWindow() const;
    // Wayland: a menu opened from a layer-shell surface (dock, statusbar) can't
    // be an xdg_popup there (layershellqt: "Cannot attach popup of unknown
    // type"): it never maps, yet Qt keeps it open with its grab and the host
    // stops taking input. Such menus become overlay layer surfaces instead.
    void setupLayerSurface(QWindow* host);
    void layerActiveChanged();

    QQuickItem* m_parentItem;
    QPointer<QQuickItem> m_contentItem;
    bool m_mouseMoved;
    bool m_dismissed;
    bool m_layerMode = false;
    bool m_wasActive = false;
};

#endif
