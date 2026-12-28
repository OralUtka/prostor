#include "treemap.h"
#include "backend.h"

#include <QPainter>
#include <algorithm>

Treemap::Treemap(QQuickItem *parent) : QQuickPaintedItem(parent) {}

void Treemap::setSource(Backend *source) {
    m_source = source;
    // The boxes point into the tree, so forget them before it can change.
    connect(source, &Backend::viewChanged, this, [this] {
        m_boxes.clear();
        unhover();
        update();
    });
}

void Treemap::setLevels(int levels) {
    levels = std::clamp(levels, 1, 6);
    if (levels == m_levels) return;
    m_levels = levels;
    emit levelsChanged();
    unhover();
    update();
}

// Bruls et al.: fill the shorter side with a row, growing it while the
// rectangles get closer to squares. Sizes must be sorted, largest first.
QList<QRectF> Treemap::squarify(const QList<double> &sizes, QRectF area) {
    QList<QRectF> result;
    double total = 0;
    for (double s : sizes) total += s;
    if (total <= 0 || area.isEmpty()) return result;
    const double scale = area.width() * area.height() / total;

    int i = 0;
    while (i < sizes.size()) {
        const double side = std::min(area.width(), area.height());
        double sum = 0, worst = 1e300;
        int end = i;
        while (end < sizes.size()) {
            const double next = sum + sizes[end] * scale;
            const double first = sizes[i] * scale, last = sizes[end] * scale;
            if (last <= 0) break;
            const double ratio = std::max(side * side * first / (next * next), next * next / (side * side * last));
            if (ratio > worst) break;
            worst = ratio;
            sum = next;
            ++end;
        }
        if (end == i) break;
        const double thickness = sum / side;
        double offset = 0;
        const bool column = area.width() >= area.height();
        for (; i < end; ++i) {
            const double length = sizes[i] * scale / thickness;
            result << (column ? QRectF(area.x(), area.y() + offset, thickness, length)
                              : QRectF(area.x() + offset, area.y(), length, thickness));
            offset += length;
        }
        if (column) area.setLeft(area.left() + thickness);
        else area.setTop(area.top() + thickness);
    }
    return result;
}

void Treemap::paint(QPainter *painter) {
    m_boxes.clear();
    if (!m_source || !m_source->current()) return;
    QFont font = painter->font();
    font.setPixelSize(12);
    painter->setFont(font);
    layout(painter, *m_source->current(), boundingRect(), 0, -1);
}

void Treemap::layout(QPainter *painter, const Node &node, const QRectF &area, int depth, int hue) {
    QList<double> sizes;
    for (const auto &child : node.children) sizes << double(child->size);
    const auto rects = squarify(sizes, area);
    static const int hues[] = {210, 28, 140, 275, 350, 185, 52, 310};

    for (int i = 0; i < rects.size(); ++i) {
        const QRectF rect = rects[i].adjusted(1, 1, -1, -1);
        if (rect.width() < 3 || rect.height() < 3) continue;
        const Node &child = *node.children[i];
        const int own = depth == 0 ? hues[i % 8] : hue;
        const QColor fill = child.dir ? QColor::fromHsv(own, 140, std::min(90 + depth * 32, 200))
                                      : QColor::fromHsv(own, 60, 130 + depth * 20);
        painter->fillRect(rect, fill);
        painter->setPen(QColor(0, 0, 0, 110));
        painter->drawRect(rect);
        m_boxes.append({rect, &child});

        if (rect.width() < 48 || rect.height() < 18) continue;
        const QString label = (child.label.isEmpty() ? child.name : child.label) + "  " + m_source->formatSize(double(child.size));
        painter->setPen(Qt::white);
        painter->drawText(rect.adjusted(5, 2, -4, 0), Qt::AlignLeft | Qt::AlignTop,
                          painter->fontMetrics().elidedText(label, Qt::ElideMiddle, int(rect.width()) - 9));
        if (child.dir && depth + 1 < m_levels && rect.height() > 48)
            layout(painter, child, rect.adjusted(3, 19, -3, -3), depth + 1, own);
    }
}

const Treemap::Box *Treemap::boxAt(qreal x, qreal y) const {
    // Deeper boxes are painted later, so the last hit is the innermost.
    for (auto it = m_boxes.crbegin(); it != m_boxes.crend(); ++it)
        if (it->rect.contains(x, y)) return &*it;
    return nullptr;
}

QString Treemap::pathAt(qreal x, qreal y) const {
    const Box *box = boxAt(x, y);
    return box ? box->node->path() : QString();
}

void Treemap::hover(qreal x, qreal y) {
    const Box *box = boxAt(x, y);
    if (!box) { unhover(); return; }
    const Node *node = box->node;
    const QString path = node->path();
    if (path == m_hovered && box->rect == m_rect) return;
    m_hovered = path;
    m_rect = box->rect;
    const Node *view = m_source->current();
    const double share = view->size ? 100.0 * double(node->size) / double(view->size) : 0;
    m_info = m_source->formatSize(double(node->size)) + "  ·  "
             + tr("%1% of what is shown").arg(QLocale().toString(share, 'f', share < 10 ? 1 : 0));
    emit hoveredChanged();
}

void Treemap::unhover() {
    if (m_hovered.isEmpty()) return;
    m_hovered.clear();
    m_info.clear();
    m_rect = {};
    emit hoveredChanged();
}
