#pragma once

#include <QQuickPaintedItem>
#include "backend.h"



// The disk as nested rectangles, each as large as the space it takes.
class Treemap : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(Backend *source READ source WRITE setSource)
    Q_PROPERTY(int levels READ levels WRITE setLevels NOTIFY levelsChanged)
    Q_PROPERTY(QString hovered READ hovered NOTIFY hoveredChanged)
    Q_PROPERTY(QString hoveredInfo READ hoveredInfo NOTIFY hoveredChanged)
    Q_PROPERTY(QRectF hoveredRect READ hoveredRect NOTIFY hoveredChanged)

public:
    explicit Treemap(QQuickItem *parent = nullptr);

    Backend *source() const { return m_source; }
    void setSource(Backend *source);
    int levels() const { return m_levels; }
    void setLevels(int levels);
    QString hovered() const { return m_hovered; }
    QString hoveredInfo() const { return m_info; }
    QRectF hoveredRect() const { return m_rect; }
    void paint(QPainter *painter) override;

    // Path under a point, and whether it is a folder.
    Q_INVOKABLE QString pathAt(qreal x, qreal y) const;
    Q_INVOKABLE void hover(qreal x, qreal y);
    Q_INVOKABLE void unhover();

    static QList<QRectF> squarify(const QList<double> &sizes, QRectF area);

signals:
    void hoveredChanged();
    void levelsChanged();

private:
    void layout(QPainter *painter, const Node &node, const QRectF &area, int depth, int hue);
    struct Box { QRectF rect; const Node *node; };
    const Box *boxAt(qreal x, qreal y) const;

    Backend *m_source = nullptr;
    QList<Box> m_boxes;
    QString m_hovered, m_info;
    QRectF m_rect;
    int m_levels = 2;          // how many nested folders are drawn at once
};
