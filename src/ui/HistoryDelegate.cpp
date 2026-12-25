#include "HistoryDelegate.h"

#include "FileThumbnails.h"
#include "HistoryModel.h"
#include "Previews.h"

#include <QApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace clipitto::ui {

QFont scaledFont(QFont font, qreal factor)
{
    if (font.pointSizeF() > 0) {
        font.setPointSizeF(font.pointSizeF() * factor);
    } else if (font.pixelSize() > 0) {
        font.setPixelSize(qMax(1, qRound(font.pixelSize() * factor)));
    }
    return font;
}

namespace {

constexpr int kHPad = 10;
constexpr int kVPad = 6;
constexpr int kStarWidth = 18;
constexpr int kGap = 8;
constexpr int kArrowBox = 16;

using Kind = HistoryModel::Kind;

QFont bold(QFont font)
{
    font.setBold(true);
    return font;
}

QFont caption(QFont font)
{
    font = scaledFont(font, 0.85);
    font.setCapitalization(QFont::AllUppercase);
    font.setBold(true);
    return font;
}

// Lines a picture row spans: the configured preview lines, at least two so the thumbnail
// is recognizable.
int imageLines(const QModelIndex& index)
{
    const auto* model = qobject_cast<const HistoryModel*>(index.model());
    return qMax(2, model ? model->previewLineCount() : 1);
}

bool isImage(const QModelIndex& index)
{
    return index.data(HistoryModel::IsImageRole).toBool();
}

int previewLineCount(const QModelIndex& index)
{
    const QString preview = index.data(HistoryModel::PreviewRole).toString();
    return preview.isEmpty() ? 0 : int(preview.count(QLatin1Char('\n'))) + 1;
}

// A small padlock (a password copy), drawn rather than taken from a font that may lack it.
void drawPadlock(QPainter* painter, const QRectF& box, const QColor& color)
{
    const qreal h = qMin(box.height(), box.width()) * 0.8;
    const qreal w = h * 0.75;
    const QRectF body(box.center().x() - w / 2, box.center().y() - h / 2 + h * 0.4, w, h * 0.6);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(color, qMax(1.2, h / 9)));
    painter->setBrush(Qt::NoBrush);
    const QRectF shackle(body.left() + w * 0.2, body.top() - h * 0.4, w * 0.6, h * 0.8);
    painter->drawArc(shackle, 0, 180 * 16);
    painter->drawLine(QPointF(shackle.left(), shackle.center().y()), QPointF(shackle.left(), body.top()));
    painter->drawLine(QPointF(shackle.right(), shackle.center().y()), QPointF(shackle.right(), body.top()));
    painter->setPen(Qt::NoPen);
    painter->setBrush(color);
    painter->drawRoundedRect(body, h / 10, h / 10);
    painter->restore();
}

// A colour swatch: the colour over a light/dark check when it is see-through, framed.
void drawSwatch(QPainter* painter, const QRectF& box, const QColor& color, const QColor& frame)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    const QRectF inner = box.adjusted(0.5, 0.5, -0.5, -0.5);
    if (color.alpha() < 255) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(0xdd, 0xdd, 0xdd));
        painter->drawRoundedRect(inner, 3, 3);
        painter->setBrush(QColor(0x99, 0x99, 0x99));
        painter->drawRect(QRectF(inner.left(), inner.top(), inner.width() / 2, inner.height() / 2));
        painter->drawRect(QRectF(inner.center().x(), inner.center().y(), inner.width() / 2, inner.height() / 2));
    }
    painter->setPen(QPen(frame, 1));
    painter->setBrush(color);
    painter->drawRoundedRect(inner, 3, 3);
    painter->restore();
}

// A sheet of paper with a folded corner (a copied file), drawn like the padlock.
void drawFile(QPainter* painter, const QRectF& box, const QColor& color)
{
    const qreal h = box.height() * 0.85;
    const qreal w = h * 0.75;
    const QRectF page(box.center().x() - w / 2, box.center().y() - h / 2, w, h);
    const qreal fold = w * 0.4;
    QPainterPath outline;
    outline.moveTo(page.left(), page.top());
    outline.lineTo(page.right() - fold, page.top());
    outline.lineTo(page.right(), page.top() + fold);
    outline.lineTo(page.right(), page.bottom());
    outline.lineTo(page.left(), page.bottom());
    outline.closeSubpath();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(color, qMax(1.2, h / 11), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(outline);
    painter->drawLine(QPointF(page.right() - fold, page.top()), QPointF(page.right() - fold, page.top() + fold));
    painter->drawLine(QPointF(page.right() - fold, page.top() + fold), QPointF(page.right(), page.top() + fold));
    painter->restore();
}

// Quick paste's number, as a small key cap.
void drawNumber(QPainter* painter, const QRect& box, int number, const QFont& font, const QColor& color)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    QColor frame = color;
    frame.setAlphaF(0.45);
    painter->setPen(QPen(frame, 1));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
    painter->setFont(scaledFont(font, 0.8));
    painter->setPen(color);
    painter->drawText(box, Qt::AlignCenter, QString::number(number));
    painter->restore();
}

// A chevron pointing right (collapsed) or down (expanded), centered in `box`.
void drawChevron(QPainter* painter, const QRectF& box, bool expanded, const QColor& color)
{
    const QPointF c = box.center();
    const qreal s = 3.5;
    QPainterPath path;
    if (expanded) {
        path.moveTo(c.x() - s, c.y() - s / 2);
        path.lineTo(c.x(), c.y() + s / 2);
        path.lineTo(c.x() + s, c.y() - s / 2);
    } else {
        path.moveTo(c.x() - s / 2, c.y() - s);
        path.lineTo(c.x() + s / 2, c.y());
        path.lineTo(c.x() - s / 2, c.y() + s);
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(path);
    painter->restore();
}

} // namespace

QSize HistoryDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    const QFontMetrics fm(option.font);
    switch (Kind(index.data(HistoryModel::KindRole).toInt())) {
    case Kind::Header:
        return {0, QFontMetrics(caption(option.font)).height() + 2 * kVPad};
    case Kind::GroupsRoot:
    case Kind::Group:
    case Kind::Favorites:
        return {0, fm.height() + 2 * kVPad + 2};
    case Kind::Entry:
        break;
    }
    const int extra = isImage(index) ? imageLines(index) - 1 : previewLineCount(index);
    return {0, (1 + extra) * fm.height() + extra * 2 + 2 * kVPad + 2};
}

void HistoryDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    painter->save();
    const QRect r = option.rect;
    const QPalette& pal = option.palette;
    const Kind kind = Kind(index.data(HistoryModel::KindRole).toInt());

    if (kind == Kind::Header) {
        painter->setFont(caption(option.font));
        painter->setPen(pal.color(QPalette::Disabled, QPalette::Text));
        painter->drawText(r.adjusted(kHPad, 0, -kHPad, 0), Qt::AlignLeft | Qt::AlignVCenter,
                          index.data(HistoryModel::TitleRole).toString());
        painter->restore();
        return;
    }

    // Background: the platform style handles selection and hover consistently.
    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);
    opt.text.clear();
    const QWidget* widget = option.widget;
    QStyle* style = widget ? widget->style() : QApplication::style();
    style->drawPrimitive(QStyle::PE_PanelItemViewItem, &opt, painter, widget);

    const bool selected = option.state & QStyle::State_Selected;
    const QColor text = pal.color(selected ? QPalette::HighlightedText : QPalette::Text);
    QColor dim = text;
    dim.setAlphaF(0.6);
    const QFontMetrics fm(option.font);
    QRect content = r.adjusted(kHPad, kVPad, -kHPad, -kVPad);

    if (kind == Kind::GroupsRoot || kind == Kind::Group || kind == Kind::Favorites) {
        // Name, copy count, and the expand arrow at the end of the row.
        const bool expandable = index.model()->hasChildren(index);
        const QRect arrow(content.right() - kArrowBox + 1, content.top(), kArrowBox, fm.height());
        if (expandable) {
            drawChevron(painter, arrow, option.state & QStyle::State_Open, kind == Kind::GroupsRoot ? text : dim);
        }
        int right = arrow.left() - kGap;
        const int count = index.data(HistoryModel::CountRole).toInt();
        const QString countText = count > 0 ? QString::number(count) : QString();
        if (!countText.isEmpty()) {
            const int w = fm.horizontalAdvance(countText);
            painter->setPen(dim);
            painter->drawText(QRect(right - w, content.top(), w, fm.height()), Qt::AlignRight | Qt::AlignVCenter,
                              countText);
            right -= w + kGap;
        }
        int left = content.left();
        if (kind == Kind::Favorites) {
            const QString star = QStringLiteral("★");
            painter->setPen(selected ? text : pal.color(QPalette::Link));
            painter->drawText(QRect(left, content.top(), kStarWidth, fm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                              star);
            left += kStarWidth;
        }
        const QFont font = kind == Kind::GroupsRoot ? caption(option.font) : bold(option.font);
        painter->setFont(font);
        painter->setPen(kind == Kind::GroupsRoot && !selected ? pal.color(QPalette::Disabled, QPalette::Text) : text);
        const QRect label(left, content.top(), right - left, fm.height());
        painter->drawText(label, Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(font).elidedText(index.data(HistoryModel::TitleRole).toString(),
                                                        Qt::ElideRight, label.width()));
        painter->restore();
        return;
    }

    // A copy. Top-level rows keep a leading star column (empty or not) so titles line up.
    // Inside the group tree there is no such column: a copy's text starts where its sibling
    // sub-groups' names start, so the nesting reads right, and the star goes to the end.
    const bool inTree = index.parent().isValid();
    const bool favorite = index.data(HistoryModel::FavoriteRole).toBool();
    const QColor starColor = selected ? text : pal.color(QPalette::Link);
    if (index.data(HistoryModel::QuickColumnRole).toBool()) {
        const int side = fm.height();
        if (const int number = index.data(HistoryModel::QuickNumberRole).toInt(); number > 0) {
            drawNumber(painter, QRect(content.left(), content.top(), side, side), number, option.font, text);
        }
        content.setLeft(content.left() + side + kGap);
    }
    if (!inTree) {
        if (favorite) {
            painter->setPen(starColor);
            painter->drawText(QRect(content.left(), content.top(), kStarWidth, fm.height()),
                              Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("★"));
        }
        content.setLeft(content.left() + kStarWidth);
    }

    // Trailing age (and, in the tree, the star) on the first line.
    const QString age = relativeTime(index.data(HistoryModel::LastUsedRole).toDateTime(),
                                     QDateTime::currentDateTimeUtc());
    int right = content.right();
    if (!age.isEmpty()) {
        const int w = fm.horizontalAdvance(age);
        painter->setPen(dim);
        painter->drawText(QRect(right - w, content.top(), w, fm.height()), Qt::AlignRight | Qt::AlignVCenter, age);
        right -= w + kGap;
    }
    if (inTree && favorite) {
        const int w = fm.horizontalAdvance(QStringLiteral("★"));
        painter->setPen(starColor);
        painter->drawText(QRect(right - w, content.top(), w, fm.height()), Qt::AlignRight | Qt::AlignVCenter,
                          QStringLiteral("★"));
        right -= w + kGap;
    }
    // A small pill before the age.
    const auto drawTag = [&](const QString& label) {
        const QFont tagFont = scaledFont(option.font, 0.85);
        const QFontMetrics tfm(tagFont);
        const int w = tfm.horizontalAdvance(label) + 12;
        const QRect tag(right - w, content.top() + (fm.height() - tfm.height() - 2) / 2, w, tfm.height() + 2);
        QColor tagBg = text;
        tagBg.setAlphaF(0.22);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(tagBg);
        painter->drawRoundedRect(tag, tag.height() / 2.0, tag.height() / 2.0);
        painter->setFont(tagFont);
        painter->setPen(text);
        painter->drawText(tag, Qt::AlignCenter, label);
        painter->restore();
        right -= w + kGap;
    };
    if (index.data(HistoryModel::PasteOnceRole).toBool()) {
        drawTag(QObject::tr("once")); // it is forgotten after it is pasted
    }
    if (index.data(HistoryModel::ForgetsRole).toBool()) {
        drawTag(QObject::tr("forgets")); // it removes itself after a while
    }
    if (index.data(HistoryModel::SnippetRole).toBool()) {
        drawTag(QObject::tr("snippet")); // {date}, {clipboard}… are filled in when it is pasted
    }
    // Inside the group tree the group is already obvious from the position.
    const QString group = inTree ? QString() : index.data(HistoryModel::GroupRole).toString();
    if (!group.isEmpty()) {
        const QFont chipFont = scaledFont(option.font, 0.85);
        const QFontMetrics cfm(chipFont);
        const QString label = cfm.elidedText(QString(group).replace(QLatin1Char('/'), QStringLiteral(" › ")),
                                             Qt::ElideLeft, 140);
        int w = cfm.horizontalAdvance(label) + 12;
        // A copy ClipItTo filed by itself (auto grouping) wears a small "auto" tag, so it can be told from one you filed.
        const bool autoFiled = index.data(HistoryModel::AutoFiledRole).toBool();
        const QString autoLabel = QObject::tr("auto");
        const int autoWidth = autoFiled ? cfm.horizontalAdvance(autoLabel) + 10 : 0;
        w += autoWidth;
        const QRect chip(right - w, content.top() + (fm.height() - cfm.height() - 2) / 2, w, cfm.height() + 2);
        QColor chipBg = selected ? text : pal.color(QPalette::Highlight);
        chipBg.setAlphaF(0.18);
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(chipBg);
        painter->drawRoundedRect(chip, chip.height() / 2.0, chip.height() / 2.0);
        painter->setFont(chipFont);
        painter->setPen(text);
        painter->drawText(chip.adjusted(0, 0, -autoWidth, 0), Qt::AlignCenter, label);
        if (autoFiled) {
            const QRect tag = QRect(chip.right() - autoWidth - 1, chip.top() + 1, autoWidth, chip.height() - 2);
            QColor tagBg = text;
            tagBg.setAlphaF(0.22);
            painter->setBrush(tagBg);
            painter->drawRoundedRect(tag, tag.height() / 2.0, tag.height() / 2.0);
            painter->drawText(tag, Qt::AlignCenter, autoLabel);
        }
        painter->setFont(option.font);
        right -= w + kGap;
    }

    // A picture: its thumbnail first, as tall as the row's lines and at most twice as wide,
    // then the title (note or "Image 1920×1080") beside it.
    const QPixmap thumbnail = index.data(HistoryModel::ThumbnailRole).value<QPixmap>();
    if (!thumbnail.isNull()) {
        const int lines = imageLines(index);
        const int height = lines * fm.height() + (lines - 1) * 2;
        const QSize fitted = thumbnail.size().scaled(QSize(2 * height, height), Qt::KeepAspectRatio);
        const QRect box(content.left(), content.top() + (height - fitted.height()) / 2, fitted.width(), fitted.height());
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->drawPixmap(box, thumbnail);
        QColor frame = text;
        frame.setAlphaF(0.25);
        painter->setPen(frame);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5));
        content.setLeft(content.left() + fitted.width() + kGap);
        right = qMax(right, content.left());
    }

    if (index.data(HistoryModel::SecretRole).toBool()) {
        drawPadlock(painter, QRectF(content.left(), content.top(), fm.height(), fm.height()), text);
        content.setLeft(content.left() + fm.height() + kGap / 2);
    }

    // One colour: a swatch of it before the text. A list of files: a file icon, and for several files the names
    // instead of the paths (one file shows its full path).
    const QColor swatch = index.data(HistoryModel::ColorRole).value<QColor>();
    if (swatch.isValid()) {
        QColor frame = text;
        frame.setAlphaF(0.4);
        drawSwatch(painter, QRectF(content.left(), content.top(), fm.height(), fm.height()), swatch, frame);
        content.setLeft(content.left() + fm.height() + kGap / 2);
    }
    const QStringList files = index.data(HistoryModel::FilesRole).toStringList();
    if (!files.isEmpty()) {
        // A picture file shows its thumbnail (made in the background; the icon until it is there, and when there is none).
        const QPixmap pictureFile = m_thumbnails ? m_thumbnails->thumbnail(FileThumbnails::pictureAmong(files)) : QPixmap();
        if (!pictureFile.isNull()) {
            const QSize fitted = pictureFile.size().scaled(QSize(fm.height(), fm.height()), Qt::KeepAspectRatio);
            const QRect box(content.left() + (fm.height() - fitted.width()) / 2,
                            content.top() + (fm.height() - fitted.height()) / 2, fitted.width(), fitted.height());
            painter->save();
            painter->setRenderHint(QPainter::SmoothPixmapTransform);
            painter->drawPixmap(box, pictureFile);
            QColor frame = text;
            frame.setAlphaF(0.25);
            painter->setPen(frame);
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5));
            painter->restore();
        } else {
            drawFile(painter, QRectF(content.left(), content.top(), fm.height(), fm.height()), text);
        }
        content.setLeft(content.left() + fm.height() + kGap / 2);
    }

    // With a note the note stays the title; the file names are what the text shows.
    const bool hasNote = index.data(HistoryModel::HasNoteRole).toBool();
    const QString title = !files.isEmpty() && !hasNote ? preview::fileSummary(files)
                                                         : index.data(HistoryModel::TitleRole).toString();
    const bool singleFile = files.size() == 1 && !hasNote;
    const QString preview = index.data(HistoryModel::PreviewRole).toString();
    const QRect titleRect(content.left(), content.top(), right - content.left(), fm.height());
    const QFont titleFont = hasNote ? bold(option.font) : option.font;
    painter->setFont(titleFont);
    painter->setPen(text);
    painter->drawText(titleRect, Qt::AlignLeft | Qt::AlignVCenter,
                      QFontMetrics(titleFont).elidedText(title, singleFile ? Qt::ElideMiddle : Qt::ElideRight,
                                                                  titleRect.width()));
    painter->setFont(option.font);
    painter->setPen(dim);
    int y = content.top() + fm.height() + 2;
    for (const QString& line : preview.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QRect lineRect(content.left(), y, content.width(), fm.height());
        painter->drawText(lineRect, Qt::AlignLeft | Qt::AlignVCenter,
                          fm.elidedText(line, Qt::ElideRight, lineRect.width()));
        y += fm.height() + 2;
    }
    painter->restore();
}

} // namespace clipitto::ui
