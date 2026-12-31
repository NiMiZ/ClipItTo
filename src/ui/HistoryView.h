#pragma once

#include "Config.h"

#include <QPixmap>
#include <QTreeView>

#include <functional>
#include <utility>

class QKeyEvent;

namespace clipitto::ui {

class FileThumbnails;
class HistoryModel;

// The popup's list: copies in sections plus the expandable group tree. The delegate draws
// the expand arrows (at the end of the row), so the tree's own branch decoration is off.
class HistoryView : public QTreeView {
    Q_OBJECT

public:
    explicit HistoryView(QWidget* parent = nullptr);

    void setHistoryModel(HistoryModel* model);
    void selectIndex(const QModelIndex& index); // current + selected, scrolled into view
    // The first copy of the `focus` kind, else the first copy (what Enter in the search box copies).
    void selectFirstEntry(StartFocus focus = StartFocus::Pinned);
    // Scrolls to the top, then just far enough to show the current row (Pinned/Groups/headers above stay visible).
    void keepTopVisible();
    void selectFirstRow(); // the first selectable row (the Groups row when there are groups)
    QModelIndex firstSelectable() const;
    QModelIndex nextSelectable(QModelIndex from, bool down) const; // invalid at either end
    void toggleExpanded(const QModelIndex& index);
    // Shown when the model has no rows; `list` left-aligns it from the top (the "/?" help).
    void setEmptyText(const QString& text, bool list = false);
    QString emptyText() const { return m_emptyText; }
    // The larger preview of a picture row, shown on hover (null until first shown).
    QWidget* imagePreview() const { return m_preview; }
    // Thumbnails of picture files in a file list, for the hover preview (not owned).
    void setFileThumbnails(FileThumbnails* thumbnails) { m_thumbnails = thumbnails; }
    // A sharper picture for the hover preview than the stored 320 px thumbnail: asked for a copy id and the screen's
    // device pixel ratio, it returns the picture scaled for that (null = use the thumbnail).
    using PreviewSource = std::function<QPixmap(qint64 id, qreal ratio)>;
    void setPreviewSource(PreviewSource source) { m_previewSource = std::move(source); }

    // Whether Space on a row asks for the big preview (true) or is typed into the search (false: a search is on).
    void setSpacePreviews(std::function<bool()> previews) { m_spacePreviews = std::move(previews); }

signals:
    void focusSearchRequested(); // Up on the first row
    void typedText(QKeyEvent* event); // printable key or Backspace: belongs to the search bar
    void previewRequested(const QModelIndex& index); // Space, while nothing is being searched for
    void activateRequested(const QModelIndex& index); // Enter on a copy
    void pasteAsRequested(const QModelIndex& index); // Shift+Enter on a copy
    void pasteOnceRequested(const QModelIndex& index); // Ctrl+Shift+Enter on a copy: paste it and forget it
    void toggleFavoriteRequested(const QModelIndex& index);
    void togglePinRequested(const QModelIndex& index);
    void moveRequested(const QModelIndex& index, int delta); // Alt+Up (-1) / Alt+Down (+1)
    void editGroupRequested(const QModelIndex& index);
    void editNoteRequested(const QModelIndex& index);
    void renameRequested(const QModelIndex& index); // F2
    void deleteRequested(const QModelIndex& index);
    void contextMenuRequested(const QModelIndex& index, const QPoint& globalPos);

protected:
    bool viewportEvent(QEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    QModelIndex moveCursor(CursorAction action, Qt::KeyboardModifiers modifiers) override;
    void paintEvent(QPaintEvent* event) override;
    void drawBranches(QPainter*, const QRect&, const QModelIndex&) const override {}

private:
    QModelIndex lastSelectable() const;

    HistoryModel* m_model = nullptr;
    bool m_barPulledBack = false; // the next change of the scroll bar is Qt fitting it to a shorter list
    std::function<bool()> m_spacePreviews;
    QString m_emptyText;
    bool m_emptyAsList = false;
    void showImagePreview(const QModelIndex& index, const QPoint& globalPos, const QPixmap& pixmap);
    FileThumbnails* m_thumbnails = nullptr;
    PreviewSource m_previewSource;
    void hideImagePreview();
    QWidget* m_preview = nullptr; // a QLabel in a tooltip-style window
    QPersistentModelIndex m_previewIndex;
};

} // namespace clipitto::ui
