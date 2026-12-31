#include "HistoryView.h"

#include "FileThumbnails.h"
#include "HistoryModel.h"

#include <QGuiApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QScrollBar>
#include <QWheelEvent>

#include <utility>

namespace clipitto::ui {

HistoryView::HistoryView(QWidget* parent) : QTreeView(parent)
{
    setHeaderHidden(true);
    setRootIsDecorated(false);
    setIndentation(18);
    setItemsExpandable(true);
    setExpandsOnDoubleClick(false); // clicks are handled by the popup
    setUniformRowHeights(false);
    setAnimated(false);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setMouseTracking(true); // hover highlight
    viewport()->setAttribute(Qt::WA_Hover);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setFrameShape(QFrame::NoFrame);

    connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex index = indexAt(pos);
        if (index.flags() & Qt::ItemIsEnabled) {
            selectIndex(index);
            emit contextMenuRequested(index, viewport()->mapToGlobal(pos));
        }
    });
}

void HistoryView::setHistoryModel(HistoryModel* model)
{
    m_model = model;
    setModel(model);
    // A preview of a copy that is being removed (the Delete key, a sync) does not stay on screen.
    connect(model, &QAbstractItemModel::rowsAboutToBeRemoved, this, [this] { hideImagePreview(); });
    connect(model, &QAbstractItemModel::modelAboutToBeReset, this, [this] { hideImagePreview(); });
    // Reaching the end, by dragging the scroll bar, the wheel or the keys, adds older copies.
    // Not when a shorter list pulls the bar back to its end: Qt reports the range first, then corrects the value.
    connect(verticalScrollBar(), &QScrollBar::rangeChanged, model,
            [this](int, int maximum) { m_barPulledBack = verticalScrollBar()->value() > maximum; });
    connect(verticalScrollBar(), &QScrollBar::valueChanged, model, [this, model](int value) {
        if (!std::exchange(m_barPulledBack, false) && value > 0 && value == verticalScrollBar()->maximum()) {
            model->loadMore();
        }
    });
}

void HistoryView::wheelEvent(QWheelEvent* event)
{
    const QScrollBar* bar = verticalScrollBar();
    const bool atEnd = bar->value() == bar->maximum(); // also a list too short to scroll
    QTreeView::wheelEvent(event);
    if (atEnd && m_model && event->angleDelta().y() < 0) {
        m_model->loadMore();
    }
}

void HistoryView::selectIndex(const QModelIndex& index)
{
    if (index.isValid()) {
        setCurrentIndex(index); // SingleSelection: also selects
        scrollTo(index);
    }
}

void HistoryView::selectFirstEntry(StartFocus focus)
{
    if (m_model) {
        selectIndex(m_model->firstEntry(focus));
        keepTopVisible();
    }
}

void HistoryView::keepTopVisible()
{
    // Start from the top so Pinned, Groups and the section headers above the selected copy stay
    // visible, then scroll down only as far as needed to show the selection.
    scrollToTop();
    if (currentIndex().isValid()) {
        scrollTo(currentIndex(), QAbstractItemView::EnsureVisible);
    }
}

void HistoryView::selectFirstRow()
{
    selectIndex(firstSelectable());
    scrollToTop();
}

QModelIndex HistoryView::firstSelectable() const
{
    if (!m_model || m_model->rowCount() == 0) {
        return {};
    }
    const QModelIndex first = m_model->index(0, 0);
    return (first.flags() & Qt::ItemIsSelectable) ? first : nextSelectable(first, true);
}

QModelIndex HistoryView::lastSelectable() const
{
    if (!m_model || m_model->rowCount() == 0) {
        return {};
    }
    // The last visible row: descend into expanded last children.
    QModelIndex last = m_model->index(m_model->rowCount() - 1, 0);
    while (isExpanded(last) && m_model->rowCount(last) > 0) {
        last = m_model->index(m_model->rowCount(last) - 1, 0, last);
    }
    return (last.flags() & Qt::ItemIsSelectable) ? last : nextSelectable(last, false);
}

QModelIndex HistoryView::nextSelectable(QModelIndex from, bool down) const
{
    for (QModelIndex i = down ? indexBelow(from) : indexAbove(from); i.isValid();
         i = down ? indexBelow(i) : indexAbove(i)) {
        if (i.flags() & Qt::ItemIsSelectable) {
            return i;
        }
    }
    return {};
}

void HistoryView::toggleExpanded(const QModelIndex& index)
{
    if (m_model && m_model->isExpandable(index)) {
        setExpanded(index, !isExpanded(index));
    }
}

void HistoryView::setEmptyText(const QString& text, bool list)
{
    m_emptyText = text;
    m_emptyAsList = list;
    viewport()->update();
}

void HistoryView::paintEvent(QPaintEvent* event)
{
    QTreeView::paintEvent(event);
    if (m_model && m_model->rowCount() == 0 && !m_emptyText.isEmpty()) {
        QPainter painter(viewport());
        painter.setPen(palette().color(QPalette::Disabled, QPalette::Text));
        painter.drawText(viewport()->rect().adjusted(16, 16, -16, -16), (m_emptyAsList ? Qt::AlignLeft | Qt::AlignTop : Qt::AlignCenter) | Qt::TextWordWrap,
                         m_emptyText);
    }
}

QModelIndex HistoryView::moveCursor(CursorAction action, Qt::KeyboardModifiers modifiers)
{
    if (!m_model) {
        return QTreeView::moveCursor(action, modifiers);
    }
    const QModelIndex current = currentIndex();
    QModelIndex target;
    switch (action) {
    case MoveUp:
    case MovePrevious:
        target = current.isValid() ? nextSelectable(current, false) : lastSelectable();
        break;
    case MoveDown:
    case MoveNext:
        target = current.isValid() ? nextSelectable(current, true) : firstSelectable();
        break;
    case MoveHome:
        target = firstSelectable();
        break;
    case MoveEnd:
        target = lastSelectable();
        break;
    case MoveLeft:
    case MoveRight:
        return QTreeView::moveCursor(action, modifiers); // collapse / expand / parent / child
    default: {
        // Page moves: let the tree pick a row, then settle on the nearest selectable one.
        const QModelIndex index = QTreeView::moveCursor(action, modifiers);
        if (!index.isValid() || (index.flags() & Qt::ItemIsSelectable)) {
            return index;
        }
        target = nextSelectable(index, true);
        if (!target.isValid()) {
            target = nextSelectable(index, false);
        }
    }
    }
    return target.isValid() ? target : current;
}

bool HistoryView::viewportEvent(QEvent* event)
{
    switch (event->type()) {
    case QEvent::ToolTip: {
        // Pictures get a larger preview instead of a text tooltip.
        auto* help = static_cast<QHelpEvent*>(event);
        const QModelIndex index = indexAt(help->pos());
        const QPixmap thumbnail = index.data(HistoryModel::ThumbnailRole).value<QPixmap>();
        if (!thumbnail.isNull()) {
            // The picture itself, scaled for this screen, when the owner can supply it: the stored thumbnail is
            // 320 pixels, which is soft on a high-DPI screen.
            QPixmap sharp;
            if (m_previewSource) {
                const QScreen* screen = QGuiApplication::screenAt(help->globalPos());
                sharp = m_previewSource(index.data(HistoryModel::IdRole).toLongLong(),
                                        screen ? screen->devicePixelRatio() : devicePixelRatioF());
            }
            showImagePreview(index, help->globalPos(), sharp.isNull() ? thumbnail : sharp);
            return true;
        }
        // A picture file in a copied file list: its thumbnail, once the row has asked for it (and it is made).
        if (m_thumbnails) {
            const QStringList files = index.data(HistoryModel::FilesRole).toStringList();
            const QPixmap picture = files.isEmpty() ? QPixmap() : m_thumbnails->thumbnail(FileThumbnails::pictureAmong(files));
            if (!picture.isNull()) {
                showImagePreview(index, help->globalPos(), picture);
                return true;
            }
        }
        hideImagePreview();
        break;
    }
    case QEvent::MouseMove:
        if (m_preview && m_preview->isVisible()
            && indexAt(static_cast<QMouseEvent*>(event)->position().toPoint()) != m_previewIndex) {
            hideImagePreview();
        }
        break;
    case QEvent::Leave:
    case QEvent::Wheel:
        hideImagePreview();
        break;
    default:
        break;
    }
    return QTreeView::viewportEvent(event);
}

void HistoryView::hideEvent(QHideEvent* event)
{
    hideImagePreview();
    QTreeView::hideEvent(event);
}

void HistoryView::showImagePreview(const QModelIndex& index, const QPoint& globalPos, const QPixmap& pixmap)
{
    if (!m_preview) {
        auto* label = new QLabel(this, Qt::ToolTip | Qt::FramelessWindowHint);
        label->setFrameShape(QFrame::Box);
        label->setMargin(2);
        label->setAlignment(Qt::AlignCenter);
        m_preview = label;
    }
    auto* label = static_cast<QLabel*>(m_preview);
    label->setPixmap(pixmap);
    label->adjustSize();
    // Below and right of the pointer, kept on its screen.
    QPoint pos = globalPos + QPoint(16, 16);
    // screenAt has no answer on Wayland (no global positions): then the view's own screen.
    QScreen* screen = QGuiApplication::screenAt(globalPos);
    if (!screen) {
        screen = this->screen();
    }
    if (screen) {
        const QRect area = screen->availableGeometry();
        pos.setX(qMin(pos.x(), area.right() + 1 - label->width()));
        if (pos.y() + label->height() > area.bottom() + 1) {
            pos.setY(globalPos.y() - 16 - label->height()); // above, when there's no room below
        }
    }
    label->move(pos);
    label->show();
    m_previewIndex = index;
}

void HistoryView::hideImagePreview()
{
    if (m_preview) {
        m_preview->hide();
        static_cast<QLabel*>(m_preview)->clear(); // don't keep a deleted picture around
    }
    m_previewIndex = QPersistentModelIndex();
}

void HistoryView::keyPressEvent(QKeyEvent* event)
{
    const QModelIndex current = currentIndex();
    const Qt::KeyboardModifiers mods = event->modifiers() & ~Qt::KeypadModifier;

    if (mods == Qt::ControlModifier) {
        switch (event->key()) {
        case Qt::Key_S:
            emit toggleFavoriteRequested(current);
            return;
        case Qt::Key_P:
            emit togglePinRequested(current);
            return;
        case Qt::Key_G:
            emit editGroupRequested(current);
            return;
        case Qt::Key_E:
            emit editNoteRequested(current);
            return;
        default:
            break;
        }
    }

    if (mods == Qt::NoModifier && event->key() == Qt::Key_F2) {
        emit renameRequested(current);
        return;
    }

    if (mods == Qt::AltModifier && (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down)) {
        if (current.isValid()) {
            emit moveRequested(current, event->key() == Qt::Key_Up ? -1 : 1);
        }
        return;
    }

    switch (event->key()) {
    case Qt::Key_Up:
        if (!current.isValid() || !nextSelectable(current, false).isValid()) {
            emit focusSearchRequested();
            return;
        }
        break;
    case Qt::Key_Down:
        if (m_model && current.isValid() && !nextSelectable(current, true).isValid()) {
            m_model->loadMore(); // a list too short to scroll; below it the key moves on
        }
        break;
    case Qt::Key_Right:
        // Right on a collapsed group opens it (and on the Groups row from anywhere in it).
        if (m_model && m_model->isExpandable(current) && !isExpanded(current)) {
            expand(current);
            return;
        }
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (mods == (Qt::ControlModifier | Qt::ShiftModifier)) {
            emit pasteOnceRequested(current);
        } else if (event->modifiers() & Qt::ShiftModifier) {
            emit pasteAsRequested(current);
        } else if (m_model && m_model->isExpandable(current)) {
            toggleExpanded(current);
        } else {
            emit activateRequested(current);
        }
        return;
    case Qt::Key_Delete:
        emit deleteRequested(current);
        return;
    case Qt::Key_Menu:
        if (current.isValid()) {
            emit contextMenuRequested(current, viewport()->mapToGlobal(visualRect(current).center()));
        }
        return;
    case Qt::Key_Backspace:
        emit typedText(event);
        return;
    case Qt::Key_Space:
        if (mods == Qt::NoModifier && current.isValid() && m_spacePreviews && m_spacePreviews()) {
            emit previewRequested(current);
            return;
        }
        emit typedText(event);
        return;
    default:
        if (!event->text().isEmpty() && event->text().at(0).isPrint()
            && !(mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
            emit typedText(event);
            return;
        }
        break;
    }
    QTreeView::keyPressEvent(event);
}

} // namespace clipitto::ui
