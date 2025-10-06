#pragma once

#include <QGraphicsView>
#include <QGraphicsPolygonItem>
#include <QGraphicsPathItem>
#include <QGraphicsTextItem>
#include <QGraphicsRectItem>
#include <QGraphicsSceneContextMenuEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QShortcut>
#include <QPen>
#include <QBrush>
#include <QVector>
#include <QMenu>
#include <QFrame>
#include <QGraphicsPathItem>

// ------------------ ShapePreviewView ------------------
class ShapePreviewView : public QGraphicsView {
    Q_OBJECT
public:
    explicit ShapePreviewView(QWidget* parent = nullptr);

public slots:
    void showPolygon(const QPolygonF& poly);
    void clear();

private:
    void updateEdgeLabels(const QPolygonF& poly);
    static QVector<QPointF> uniquePoints(const QPolygonF& poly);
    static QPointF centroid(const QVector<QPointF>& pts);

    QGraphicsScene* m_scene = nullptr;
    QGraphicsPolygonItem* m_polyItem = nullptr;
    QVector<QGraphicsTextItem*> m_edgeLabels;
};

class CustomPolygonView;

// ------------------ VertexHandle ------------------
class VertexHandle : public QObject, public QGraphicsEllipseItem {
    Q_OBJECT
public:
    VertexHandle(CustomPolygonView* view, int index, const QPointF& center, qreal r);

    int index() const { return m_index; }
    void setIndex(int i) { m_index = i; }

signals:
    void moved(int index, QPointF centerPos);
    void addRequested(int index, QPointF centerPos);
    void deleteRequested(int index);

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant& value) override;
    void contextMenuEvent(QGraphicsSceneContextMenuEvent* event) override;

private:
    CustomPolygonView* m_view;
    int   m_index;
    qreal m_r = 0.0;
};

// ------------------ EdgeControlHandle ------------------
class EdgeControlHandle : public QObject, public QGraphicsEllipseItem {
    Q_OBJECT
public:
    EdgeControlHandle(CustomPolygonView* view, int edgeIndex, const QPointF& pos, qreal r);

    int edgeIndex() const { return m_edgeIndex; }
    void setEdgeIndex(int i) { m_edgeIndex = i; }

signals:
    void moved(int edgeIndex, QPointF newPos);
    void removeCurve(int edgeIndex);

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant& value) override;
    void contextMenuEvent(QGraphicsSceneContextMenuEvent* event) override;

private:
    CustomPolygonView* m_view;
    int m_edgeIndex;
    qreal m_r;
};

// ------------------ CustomPolygonView ------------------
class CustomPolygonView : public QGraphicsView {
    Q_OBJECT
public:
    enum Unit { Feet = 0, Meters = 1, Yards = 2, Inches = 3 };

    explicit CustomPolygonView(QWidget* parent = nullptr);

    int edgesCount() const { return qMax(0, m_points.size() - 1); }
    QPolygonF polygon() const { return QPolygonF(m_points); }

    // Interpret scaling always stored as pixels-per-foot; we convert for meters display.
    void setPixelsPerFoot(double v) { m_pixelsPerFoot = (v > 0 ? v : m_pixelsPerFoot); viewport()->update(); }
    void setUnit(Unit u);
    double viewScale() const { return transform().m11(); } // uniform scale (x)

public slots:
    // Pen style UI hooks
    void setPenColor(const QColor& c);
    void setPenWidth(int w);
    void setPenStyle(Qt::PenStyle ps);

    // Polygon operations
    void clearCanvas();
    void closePolygon();
    void undoLastVertex();

signals:
    void edgesChanged(int edges);
    void closedChanged(bool closed);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void drawBackground(QPainter* painter, const QRectF& rect) override;
    void drawForeground(QPainter* painter, const QRectF& rect) override;

private slots:
    void onHandleMoved(int idx, QPointF centerPos);
    void onHandleAddRequested(int idx, QPointF centerPos);
    void onHandleDeleteRequested(int idx);

    void onEdgeCtrlMoved(int edgeIdx, QPointF pos);
    void onEdgeCtrlRemove(int edgeIdx);

private:
    struct EdgeInfo {
        bool curved = false;
        QPointF ctrl;
        EdgeControlHandle* handle = nullptr;
    };
    // Canvas rect in SCENE coordinates derived from fixed device rect
            QRectF sceneCanvasRect() const {
        return mapToScene(m_canvasRect.toRect()).boundingRect();
    }

    void updatePath();
    void buildPath(QPainterPath& path) const;

    void updateEdgeLabels();
    void rebuildVertexHandles();
    void deleteVertexHandles();

    void rebuildEdgeHandles();
    void deleteEdgeHandles();

    void ensureEdgeVector();
    void markEdgeCurved(int edgeIdx, const QPointF& ctrlPos);
    void maybeRemoveCurve(int edgeIdx);

    static QPointF centroid(const QVector<QPointF>& pts);
    static double distancePointToSegment(const QPointF& p, const QPointF& a, const QPointF& b, QPointF* closest = nullptr);

    bool isNearFirstPoint(const QPointF& scenePos, double pixelTol = 8.0) const;
    bool clickOnVertexHandle(const QPointF& scenePos) const;

    double minPixelsPerFoot() const;
    double maxPixelsPerFoot() const { return 120.0; }

    void refreshPen();
    double pixelsPerCurrentUnit() const; // helper for ruler ticks
    QGraphicsPathItem* m_previewCurveItem = nullptr; // temporary curve while dragging

    // Scene items
    QGraphicsScene* m_scene = nullptr;
    QPainterPath m_path;
    QGraphicsPathItem* m_pathItem = nullptr;
    QVector<QPointF> m_points;                // includes duplicate last when closed
    QVector<QGraphicsTextItem*> m_edgeLabels;
    QVector<VertexHandle*> m_vertexHandles;
    QVector<EdgeInfo> m_edges;
    QGraphicsRectItem* m_canvasBorder = nullptr;

    QRectF   m_canvasRect;
    QShortcut* m_undoShortcut = nullptr;
    bool     m_isClosed = false;

    // Scale
    double m_pixelsPerFoot = 10.0; // internal base
    Unit   m_unit = Feet;
    int    m_rulerThickness = 32;
    static double unitsPerFoot(Unit u);  // NEW: helper, implemented in .cpp

    // Grid
    bool   m_showGrid = true;
    int    m_gridSpacing = 20;
    QColor m_gridDotColor = QColor(200,200,200);
    int    m_gridDotRadius = 1;

    // Pen styling
    QPen        m_currentPen;
    QColor      m_penColor = Qt::blue;
    int         m_penWidth = 3;
    Qt::PenStyle m_penStyle = Qt::SolidLine;

    // Edge drag
    int     m_draggingEdgeIndex = -1;
    QPointF m_dragStartPos;

    // Thresholds
    double m_edgePickTolerance = 8.0;      // px
    double m_curveRemovalTolerance = 3.0;  // px

    friend class VertexHandle;
    friend class EdgeControlHandle;
};
