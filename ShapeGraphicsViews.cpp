#include "ShapeGraphicsViews.h"
#include <QGraphicsScene>
#include <QResizeEvent>
#include <QShowEvent>
#include <QtMath>
#include <QFont>
#include <QPainter>
#include <QAction>
#include <QCursor>

// -------------------- Tunable constants --------------------
static const int   kPreviewPenWidth     = 3;
static const int   kCanvasBorderWidth   = 2;
static const qreal kVertexHandleRadius  = 5.0;
static const qreal kEdgeCtrlRadius      = 4.0;
static const int   kLabelPointSize      = 12;
static const double FEET_TO_METERS      = 0.3048;
static double feetToMeters(double ft) { return ft * 0.3048; }
static double metersToFeet(double m)  { return m / 0.3048; }

// -------------------- Helpers --------------------
static QFont labelFont() {
    QFont f;
    f.setPointSize(kLabelPointSize);
    f.setBold(true);
    return f;
}

static void clearTextItems(QGraphicsScene* scene, QVector<QGraphicsTextItem*>& items) {
    for (auto* it : items) {
        if (it) {
            scene->removeItem(it);
            delete it;
        }
    }
    items.clear();
}

static QPointF edgeLabelPosition(const QPointF& p1, const QPointF& p2, const QPointF& ctr, qreal offset = 16.0) {
    QPointF mid = (p1 + p2) * 0.5;
    QPointF v = p2 - p1;
    QPointF n(-v.y(), v.x());
    QPointF toOut = mid - ctr;
    if (QPointF::dotProduct(n, toOut) < 0) n = -n;
    qreal len = std::hypot(n.x(), n.y());
    if (len > 1e-6) n /= len;
    return mid + n * offset;
}
// NEW: units per foot for current unit (how many target units in 1 ft)
double CustomPolygonView::unitsPerFoot(Unit u) {
    switch (u) {
    case Feet:   return 1.0;        // 1 ft per ft
    case Meters: return 0.3048;     // 0.3048 m per ft
    case Yards:  return 1.0 / 3.0;  // ~0.333 yd per ft
    case Inches: return 12.0;       // 12 in per ft
    }
    return 1.0;
}

// -------------------- ShapePreviewView --------------------
ShapePreviewView::ShapePreviewView(QWidget* parent)
    : QGraphicsView(parent),
    m_scene(new QGraphicsScene(this)),
    m_polyItem(new QGraphicsPolygonItem())
{
    setScene(m_scene);
    setRenderHint(QPainter::Antialiasing, true);
    setBackgroundBrush(Qt::white);
    QPen pen(Qt::darkRed, kPreviewPenWidth);
    m_polyItem->setPen(pen);
    m_polyItem->setBrush(QColor(180, 0, 0, 50));
    m_scene->addItem(m_polyItem);
}

QVector<QPointF> ShapePreviewView::uniquePoints(const QPolygonF& poly) {
    QVector<QPointF> pts = poly.toVector();
    if (pts.size() >= 2 && pts.first() == pts.last()) pts.removeLast();
    return pts;
}

QPointF ShapePreviewView::centroid(const QVector<QPointF>& pts) {
    if (pts.isEmpty()) return QPointF(0,0);
    QPointF c(0,0);
    for (const auto& p : pts) c += p;
    return c / qreal(pts.size());
}

void ShapePreviewView::clear() {
    m_polyItem->setPolygon(QPolygonF());
    clearTextItems(m_scene, m_edgeLabels);
    m_scene->setSceneRect(QRectF(0,0,1,1));
}

void ShapePreviewView::showPolygon(const QPolygonF& poly) {
    m_polyItem->setPolygon(poly);
    updateEdgeLabels(poly);
    if (poly.isEmpty()) {
        m_scene->setSceneRect(QRectF(0,0,1,1));
        return;
    }
    m_scene->setSceneRect(m_scene->itemsBoundingRect().adjusted(-20, -20, 20, 20));
    fitInView(m_scene->sceneRect(), Qt::KeepAspectRatio);
}

void ShapePreviewView::updateEdgeLabels(const QPolygonF& poly) {
    clearTextItems(m_scene, m_edgeLabels);
    QVector<QPointF> pts = uniquePoints(poly);
    if (pts.size() < 2) return;
    QPointF ctr = centroid(pts);
    const int n = pts.size();
    for (int i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        QPointF pos = edgeLabelPosition(pts[i], pts[j], ctr);
        auto* label = new QGraphicsTextItem(QString::number(i + 1));
        label->setFont(labelFont());
        label->setDefaultTextColor(Qt::black);
        label->setZValue(100);
        label->setPos(pos);
        m_scene->addItem(label);
        m_edgeLabels.push_back(label);
    }
}

// -------------------- VertexHandle --------------------
VertexHandle::VertexHandle(CustomPolygonView* view, int index, const QPointF& center, qreal r)
    : QObject(view), QGraphicsEllipseItem(), m_view(view), m_index(index), m_r(r)
{
    setRect(QRectF(-m_r, -m_r, 2*m_r, 2*m_r));
    setPos(center);
    setBrush(QBrush(Qt::darkBlue));
    setPen(QPen(Qt::darkBlue, 1.0));
    setZValue(200);
    setFlags(QGraphicsItem::ItemIsMovable | QGraphicsItem::ItemIsSelectable | QGraphicsItem::ItemSendsGeometryChanges);
    setCursor(Qt::SizeAllCursor);
}

// 3) Constrain vertex and edge control handles using SCENE rect derived from fixed device rect
QVariant VertexHandle::itemChange(GraphicsItemChange change, const QVariant& value) {
    if (change == QGraphicsItem::ItemPositionChange) {
        const QRectF rectScene = m_view->sceneCanvasRect().adjusted(m_r, m_r, -m_r, -m_r);
        QPointF p = value.toPointF();
        p.setX(qBound(rectScene.left(), p.x(), rectScene.right()));
        p.setY(qBound(rectScene.top(),  p.y(), rectScene.bottom()));
        return p;
    } else if (change == QGraphicsItem::ItemPositionHasChanged) {
        emit moved(m_index, pos());
    }
    return QGraphicsEllipseItem::itemChange(change, value);
}


void VertexHandle::contextMenuEvent(QGraphicsSceneContextMenuEvent* event) {
    QMenu menu;
    QAction* addHere = menu.addAction("Add point here");
    QAction* delHere = menu.addAction("Delete this point");
    QAction* chosen = menu.exec(event->screenPos());
    if (chosen == addHere) {
        emit addRequested(m_index, pos());
        event->accept();
    } else if (chosen == delHere) {
        emit deleteRequested(m_index);
        event->accept();
    } else {
        event->ignore();
    }
}

// -------------------- EdgeControlHandle --------------------
EdgeControlHandle::EdgeControlHandle(CustomPolygonView* view, int edgeIndex, const QPointF& p, qreal r)
    : QObject(view), QGraphicsEllipseItem(), m_view(view), m_edgeIndex(edgeIndex), m_r(r)
{
    setRect(QRectF(-m_r, -m_r, 2*m_r, 2*m_r));
    setPos(p);
    setBrush(QBrush(Qt::white));
    setPen(QPen(QColor("#00897B"), 1.2, Qt::SolidLine));
    setZValue(190);
    setFlags(QGraphicsItem::ItemIsMovable | QGraphicsItem::ItemIsSelectable | QGraphicsItem::ItemSendsGeometryChanges);
    setCursor(Qt::CrossCursor);
}

QVariant EdgeControlHandle::itemChange(GraphicsItemChange change, const QVariant& value) {
    if (change == QGraphicsItem::ItemPositionChange) {
        const qreal r = m_r;
        const QRectF rectScene = m_view->sceneCanvasRect().adjusted(r, r, -r, -r);
        QPointF p = value.toPointF();
        p.setX(qBound(rectScene.left(), p.x(), rectScene.right()));
        p.setY(qBound(rectScene.top(),  p.y(), rectScene.bottom()));
        return p;
    } else if (change == QGraphicsItem::ItemPositionHasChanged) {
        emit moved(m_edgeIndex, pos());
    }
    return QGraphicsEllipseItem::itemChange(change, value);
}

void EdgeControlHandle::contextMenuEvent(QGraphicsSceneContextMenuEvent* event) {
    QMenu menu;
    QAction* removeCurveAct = menu.addAction("Remove curve");
    QAction* chosen = menu.exec(event->screenPos());
    if (chosen == removeCurveAct) {
        emit removeCurve(m_edgeIndex);
        event->accept();
    } else {
        event->ignore();
    }
}

// -------------------- CustomPolygonView --------------------
CustomPolygonView::CustomPolygonView(QWidget* parent)
    : QGraphicsView(parent),
    m_scene(new QGraphicsScene(this)),
    m_pathItem(new QGraphicsPathItem())
{
    setScene(m_scene);
    setRenderHint(QPainter::Antialiasing, true);
    setFrameShape(QFrame::NoFrame);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setBackgroundBrush(Qt::white);

    // NEW: zoom behavior anchors
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);

    // (Place the following block once)
    setViewportUpdateMode(QGraphicsView::BoundingRectViewportUpdate);

    m_previewCurveItem = new QGraphicsPathItem();
    // Use current pen width if you store it; otherwise pick a reasonable value (e.g. m_penWidth or 3)
    qreal previewWidth = m_penWidth > 0 ? m_penWidth : 3;
    m_previewCurveItem->setPen(QPen(QColor(0,170,170,180), previewWidth,
                                    Qt::DashLine, Qt::RoundCap, Qt::RoundJoin));
    m_previewCurveItem->setZValue(500);       // above main polygon
    m_previewCurveItem->setVisible(false);
    scene()->addItem(m_previewCurveItem);

    m_canvasRect = QRectF(0,0,0,0);
    m_scene->setSceneRect(QRectF(0,0,0,0));

    QPen borderPen(QColor(160,160,160), kCanvasBorderWidth, Qt::DashLine);
    m_canvasBorder = m_scene->addRect(m_canvasRect, borderPen);
    m_canvasBorder->setZValue(-2000);

    m_scene->addItem(m_pathItem);
    refreshPen();

    m_undoShortcut = new QShortcut(QKeySequence::Undo, this);
    connect(m_undoShortcut, &QShortcut::activated, this, &CustomPolygonView::undoLastVertex);
}

// Update setUnit(Unit u) (unchanged signature), ensure it triggers a redraw:
void CustomPolygonView::setUnit(Unit u) {
    if (m_unit == u) return;
    m_unit = u;
    updatePath();          // refresh labels using new unit
    viewport()->update();  // redraw rulers
}

double CustomPolygonView::pixelsPerCurrentUnit() const {
    // base stored as px per foot
    // return (m_unit == Feet) ? m_pixelsPerFoot : (m_pixelsPerFoot * (1.0 / FEET_TO_METERS)); // px per meter

    return m_pixelsPerFoot / unitsPerFoot(m_unit);    // px per unit = (px per foot) / (units per foot)
}

void CustomPolygonView::refreshPen() {
    m_currentPen = QPen(m_penColor, m_penWidth, m_penStyle, Qt::SquareCap, Qt::RoundJoin);
    m_pathItem->setPen(m_currentPen);
}

void CustomPolygonView::setPenColor(const QColor& c) {
    if (c == m_penColor) return;
    m_penColor = c;
    refreshPen();
    viewport()->update();
}

void CustomPolygonView::setPenWidth(int w) {
    w = std::clamp(w, 1, 60);
    if (w == m_penWidth) return;
    m_penWidth = w;
    refreshPen();
    viewport()->update();
}

void CustomPolygonView::setPenStyle(Qt::PenStyle ps) {
    if (ps == m_penStyle) return;
    m_penStyle = ps;
    refreshPen();
    viewport()->update();
}

// 2) Keep m_canvasRect as a DEVICE rectangle on show/resize
void CustomPolygonView::showEvent(QShowEvent* event) {
    QGraphicsView::showEvent(event);
    const int t = m_rulerThickness;
    const QRect vp = viewport()->rect();
    m_canvasRect = QRectF(t, t, vp.width() - t, vp.height() - t); // device-space
    m_scene->setSceneRect(QRectF(0,0, vp.width(), vp.height()));
}


void CustomPolygonView::resizeEvent(QResizeEvent* event) {
    QGraphicsView::resizeEvent(event);
    const int t = m_rulerThickness;
    const QRect vp = viewport()->rect();
    m_canvasRect = QRectF(t, t, vp.width() - t, vp.height() - t); // device-space
    m_scene->setSceneRect(QRectF(0,0, vp.width(), vp.height()));
}


bool CustomPolygonView::clickOnVertexHandle(const QPointF& scenePos) const {
    for (auto* h : m_vertexHandles) {
        if (!h) continue;
        if (h->contains(h->mapFromScene(scenePos)))
            return true;
    }
    return false;
}

double CustomPolygonView::distancePointToSegment(const QPointF& p, const QPointF& a, const QPointF& b, QPointF* closest) {
    QPointF ab = b - a;
    double ab2 = QPointF::dotProduct(ab, ab);
    if (ab2 < 1e-9) {
        if (closest) *closest = a;
        return std::hypot(p.x()-a.x(), p.y()-a.y());
    }
    double t = QPointF::dotProduct(p - a, ab) / ab2;
    t = std::clamp(t, 0.0, 1.0);
    QPointF c = a + ab * t;
    if (closest) *closest = c;
    return std::hypot(p.x()-c.x(), p.y()-c.y());
}

void CustomPolygonView::mousePressEvent(QMouseEvent* event) {
    const QPointF scenePos = mapToScene(event->pos());
    m_draggingEdgeIndex = -1;

    const QRectF rectScene = sceneCanvasRect();

    if (rectScene.contains(scenePos)) {
        if (clickOnVertexHandle(scenePos)) {
            QGraphicsView::mousePressEvent(event);
            return;
        }
        if (!m_isClosed) {
            if (m_points.size() >= 3 && isNearFirstPoint(scenePos, 10.0)) {
                closePolygon();
                QGraphicsView::mousePressEvent(event);
                return;
            }
            m_points.push_back(scenePos);
            ensureEdgeVector();
            rebuildVertexHandles();
            updatePath();
            emit edgesChanged(edgesCount());
            QGraphicsView::mousePressEvent(event);
            return;
        }
        if (m_points.size() >= 2) {
            int edgeCount = m_points.size() - 1;
            double bestDist = 1e9;
            int bestEdge = -1;
            for (int i = 0; i < edgeCount; ++i) {
                QPointF a = m_points[i];
                QPointF b = m_points[i+1];
                QPointF closest;
                double d = distancePointToSegment(scenePos, a, b, &closest);
                if (d < bestDist) { bestDist = d; bestEdge = i; }
            }
            if (bestEdge >= 0 && bestDist <= m_edgePickTolerance) {
                m_draggingEdgeIndex = bestEdge;
                if (!m_edges[bestEdge].curved) {
                    markEdgeCurved(bestEdge, scenePos);
                } else {
                    m_edges[bestEdge].ctrl = scenePos;
                    if (m_edges[bestEdge].handle) m_edges[bestEdge].handle->setPos(scenePos);
                    updatePath();
                }
                event->accept();
                return;
            }
        }
    }
    QGraphicsView::mousePressEvent(event);
/*    const QPointF scenePos = mapToScene(event->pos());
    m_draggingEdgeIndex = -1;

    if (m_canvasRect.contains(scenePos)) {
        if (clickOnVertexHandle(scenePos)) {
            QGraphicsView::mousePressEvent(event);
            return;
        }
        if (!m_isClosed) {
            if (m_points.size() >= 3 && isNearFirstPoint(scenePos, 10.0)) {
                closePolygon();
                QGraphicsView::mousePressEvent(event);
                return;
            }
            m_points.push_back(scenePos);
            ensureEdgeVector();
            rebuildVertexHandles();
            updatePath();
            emit edgesChanged(edgesCount());
            QGraphicsView::mousePressEvent(event);
            return;
        }
        // if (m_points.size() >= 2) {
        //     int lastIndex = (m_points.last() == m_points.first()) ? m_points.size()-2 : m_points.size()-1;
        if (m_points.size() >= 2) {
           // Ensure we test every segment including the last duplicate->first segment
            int edgeCount = m_points.size() - 1;
            double bestDist = 1e9;
            int bestEdge = -1;
            for (int i = 0; i < edgeCount; ++i) {
                QPointF a = m_points[i];
                QPointF b = m_points[i+1];
                QPointF closest;
                double d = distancePointToSegment(scenePos, a, b, &closest);
                if (d < bestDist) {
                    bestDist = d;
                    bestEdge = i;
                }
            }
            if (bestEdge >= 0 && bestDist <= m_edgePickTolerance) {
                m_draggingEdgeIndex = bestEdge;
                if (!m_edges[bestEdge].curved) {
                    markEdgeCurved(bestEdge, scenePos);
                } else {
                    m_edges[bestEdge].ctrl = scenePos;
                    if (m_edges[bestEdge].handle)
                        m_edges[bestEdge].handle->setPos(scenePos);
                    updatePath();
                }
                event->accept();
                return;
            }
        }
    }
    QGraphicsView::mousePressEvent(event);*/
}

void CustomPolygonView::mouseMoveEvent(QMouseEvent* event) {
    if (m_draggingEdgeIndex >= 0) {
        QPointF scenePos = mapToScene(event->pos());
        const QRectF rectScene = sceneCanvasRect();
        if (!rectScene.contains(scenePos)) {
            scenePos = QPointF(qBound(rectScene.left(), scenePos.x(), rectScene.right()),
                               qBound(rectScene.top(),  scenePos.y(), rectScene.bottom()));
        }
        m_edges[m_draggingEdgeIndex].ctrl = scenePos;
        if (m_edges[m_draggingEdgeIndex].handle)
            m_edges[m_draggingEdgeIndex].handle->setPos(scenePos);
        updatePath();
        event->accept();
        return;
    }
    QGraphicsView::mouseMoveEvent(event);
/*    if (m_draggingEdgeIndex >= 0) {
        QPointF scenePos = mapToScene(event->pos());
        if (!m_canvasRect.contains(scenePos))
            scenePos = QPointF(qBound(m_canvasRect.left(), scenePos.x(), m_canvasRect.right()),
                               qBound(m_canvasRect.top(), scenePos.y(), m_canvasRect.bottom()));

        m_edges[m_draggingEdgeIndex].ctrl = scenePos;
        if (m_edges[m_draggingEdgeIndex].handle)
            m_edges[m_draggingEdgeIndex].handle->setPos(scenePos);
        updatePath();
        event->accept();
        return;
    }
    QGraphicsView::mouseMoveEvent(event);*/
}

void CustomPolygonView::mouseReleaseEvent(QMouseEvent* event) {
    if (m_draggingEdgeIndex >= 0) {
        maybeRemoveCurve(m_draggingEdgeIndex);
        m_draggingEdgeIndex = -1;
        event->accept();
        return;
    }
    QGraphicsView::mouseReleaseEvent(event);
}

void CustomPolygonView::mouseDoubleClickEvent(QMouseEvent* event) {
    Q_UNUSED(event);
    closePolygon();
    QGraphicsView::mouseDoubleClickEvent(event);
}

void CustomPolygonView::keyPressEvent(QKeyEvent* event) {
    if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_Z) {
        undoLastVertex();
        event->accept();
        return;
    }
    QGraphicsView::keyPressEvent(event);
}

// 6) Rulers: keep your existing device-space drawForeground you already added.
// (No change needed here if you already resetTransform() for rulers.)

// 7) Wheel zoom (view transform) – keep the version that scales the view, not m_pixelsPerFoot.
void CustomPolygonView::wheelEvent(QWheelEvent* event) {
    if (event->modifiers() & Qt::ControlModifier) {
        const int delta = event->angleDelta().y();
        const double base = 1.08;
        double s = viewScale();
        constexpr double kMinScale = 0.25;
        constexpr double kMaxScale = 4.00;

        if (delta > 0) {
            s /= std::pow(base, std::abs(delta) / 120.0); // zoom in -> polygon smaller
        } else if (delta < 0) {
            s *= std::pow(base, std::abs(delta) / 120.0); // zoom out -> polygon bigger
        }

        s = std::clamp(s, kMinScale, kMaxScale);
        QTransform t; t.scale(s, s);
        setTransform(t);

        viewport()->update();
        event->accept();
        return;
    }
    QGraphicsView::wheelEvent(event);
/*    if (event->modifiers() & Qt::ControlModifier) {
        const int delta = event->angleDelta().y();
        const double factor = std::pow(1.12, delta / 120.0);
        const double minPPF = minPixelsPerFoot();
        const double maxPPF = maxPixelsPerFoot();
        m_pixelsPerFoot = qBound(minPPF, m_pixelsPerFoot * factor, maxPPF);
        updatePath();
        viewport()->update();
        event->accept();
        return;
    }
    QGraphicsView::wheelEvent(event);*/
}

void CustomPolygonView::updatePath() {
    m_path = QPainterPath();
    buildPath(m_path);
    m_pathItem->setPath(m_path);
    updateEdgeLabels();
}

void CustomPolygonView::buildPath(QPainterPath& path) const {
    if (m_points.isEmpty()) return;
    path.moveTo(m_points[0]);
    int segCount = m_points.size() - 1;
    if (segCount <= 0) return;

    for (int i = 0; i < segCount; ++i) {
        QPointF p2 = m_points[i+1];
        if (i < m_edges.size() && m_edges[i].curved) {
            path.quadTo(m_edges[i].ctrl, p2);
        } else {
            path.lineTo(p2);
        }
    }
}

QPointF CustomPolygonView::centroid(const QVector<QPointF>& pts) {
    if (pts.isEmpty()) return QPointF(0,0);
    QPointF c(0,0);
    int count = pts.size();
    if (count >= 2 && pts.first() == pts.last()) count -= 1;
    for (int i = 0; i < count; ++i) c += pts[i];
    return c / qreal(count);
}
/*
void CustomPolygonView::updateEdgeLabels() {
    clearTextItems(m_scene, m_edgeLabels);
    int n = m_points.size();
    if (n < 2) return;

    int edgeCount = n - 1;
    QPointF ctr = centroid(m_points);

    for (int i = 0; i < edgeCount; ++i) {
        QPointF p1 = m_points[i];
        QPointF p2 = m_points[i+1];
        double lenPx = QLineF(p1, p2).length(); // straight-line length (approx if curved)
        double lenFeet = (m_pixelsPerFoot > 0.0) ? (lenPx / m_pixelsPerFoot) : lenPx;
        double val = (m_unit == Feet) ? lenFeet : (lenFeet * FEET_TO_METERS);
        QString unitStr = (m_unit == Feet) ? "ft" : "m";
        QString txt = QString("%1 (%2 %3)")
                          .arg(i + 1)
                          .arg(QString::number(val, 'f', (val >= 10 ? 0 : 1)))
                          .arg(unitStr);

        QPointF pos = edgeLabelPosition(p1, p2, ctr, 16.0);
        auto* label = new QGraphicsTextItem(txt);
        label->setFont(labelFont());
        label->setDefaultTextColor(Qt::black);
        label->setZValue(100);
        label->setPos(pos);
        m_scene->addItem(label);
        m_edgeLabels.push_back(label);
    }
}
*/
// Replace updateEdgeLabels() body with this version to support new units:
void CustomPolygonView::updateEdgeLabels() {
    clearTextItems(m_scene, m_edgeLabels);
    int n = m_points.size();
    if (n < 2) return;

    int edgeCount = n - 1;
    QPointF ctr = centroid(m_points);

    const char* unitStr = "ft";
    switch (m_unit) {
    case Feet:   unitStr = "ft"; break;
    case Meters: unitStr = "m";  break;
    case Yards:  unitStr = "yd"; break;
    case Inches: unitStr = "in"; break;
    }

    for (int i = 0; i < edgeCount; ++i) {
        QPointF p1 = m_points[i];
        QPointF p2 = m_points[i+1];
        double lenPx   = QLineF(p1, p2).length();
        double lenFeet = (m_pixelsPerFoot > 0.0) ? (lenPx / m_pixelsPerFoot) : lenPx;

        // Convert feet -> active unit using unitsPerFoot
        double val = lenFeet * unitsPerFoot(m_unit);
        QString txt = QString("%1 (%2 %3)")
                          .arg(i + 1)
                          .arg(QString::number(val, 'f', (val >= 10 ? 0 : 1)))
                          .arg(unitStr);

        QPointF pos = edgeLabelPosition(p1, p2, ctr, 16.0);
        auto* label = new QGraphicsTextItem(txt);
        label->setFont(labelFont());
        label->setDefaultTextColor(Qt::black);
        label->setZValue(100);
        label->setPos(pos);
        m_scene->addItem(label);
        m_edgeLabels.push_back(label);
    }
}

void CustomPolygonView::clearCanvas() {
    m_isClosed = false;
    m_points.clear();
    deleteVertexHandles();
    deleteEdgeHandles();
    m_edges.clear();
    clearTextItems(m_scene, m_edgeLabels);
    m_pathItem->setPath(QPainterPath());
    emit closedChanged(false);
}

void CustomPolygonView::closePolygon() {
    if (m_isClosed) return;
    if (m_points.size() >= 3) {
        if (m_points.last() != m_points.first()) m_points.push_back(m_points.first());
        m_isClosed = true;
        ensureEdgeVector();
        rebuildVertexHandles();
        rebuildEdgeHandles();
        updatePath();
        emit edgesChanged(edgesCount());
        emit closedChanged(true);
    }
}

void CustomPolygonView::undoLastVertex() {
    if (m_points.isEmpty()) return;
    if (m_isClosed) {
        if (m_points.size() >= 2 && m_points.last() == m_points.first())
            m_points.pop_back();
        m_isClosed = false;
        emit closedChanged(false);
    } else {
        m_points.pop_back();
    }
    ensureEdgeVector();
    rebuildVertexHandles();
    rebuildEdgeHandles();
    updatePath();
    emit edgesChanged(edgesCount());
}

bool CustomPolygonView::isNearFirstPoint(const QPointF& scenePos, double pixelTol) const {
    if (m_points.isEmpty()) return false;
    QPointF p0 = m_points.first();
    double d = std::hypot(scenePos.x() - p0.x(), scenePos.y() - p0.y());
    return d <= pixelTol;
}

double CustomPolygonView::minPixelsPerFoot() const {
    const int t = m_rulerThickness;
    const double w = qMax(0, viewport()->width()  - t);
    const double h = qMax(0, viewport()->height() - t);
    const double minHoriz = (w > 0 ? w / 2000.0 : 0.1);
    const double minVert  = (h > 0 ? h / 2000.0 : 0.1);
    return std::max(0.1, std::min(minHoriz, minVert)); // <-- changed
}

void CustomPolygonView::ensureEdgeVector() {
    int segCount = qMax(0, m_points.size() - 1);
    if (m_edges.size() > segCount) {
        for (int i = segCount; i < m_edges.size(); ++i) {
            if (m_edges[i].handle) {
                m_scene->removeItem(m_edges[i].handle);
                delete m_edges[i].handle;
            }
        }
        m_edges.resize(segCount);
    } else if (m_edges.size() < segCount) {
        int old = m_edges.size();
        m_edges.resize(segCount);
        for (int i = old; i < segCount; ++i) {
            m_edges[i].curved = false;
            m_edges[i].handle = nullptr;
        }
    }
}

void CustomPolygonView::markEdgeCurved(int edgeIdx, const QPointF& ctrlPos) {
    if (edgeIdx < 0 || edgeIdx >= m_edges.size()) return;
    m_edges[edgeIdx].curved = true;
    m_edges[edgeIdx].ctrl = ctrlPos;
    if (!m_edges[edgeIdx].handle) {
        auto* h = new EdgeControlHandle(this, edgeIdx, ctrlPos, kEdgeCtrlRadius);
        m_edges[edgeIdx].handle = h;
        m_scene->addItem(h);
        connect(h, &EdgeControlHandle::moved, this, &CustomPolygonView::onEdgeCtrlMoved);
        connect(h, &EdgeControlHandle::removeCurve, this, &CustomPolygonView::onEdgeCtrlRemove);
    } else {
        m_edges[edgeIdx].handle->setPos(ctrlPos);
        m_edges[edgeIdx].handle->show();
    }
    updatePath();
}

void CustomPolygonView::maybeRemoveCurve(int edgeIdx) {
    if (edgeIdx < 0 || edgeIdx >= m_edges.size()) return;
    if (!m_edges[edgeIdx].curved) return;
    QPointF a = m_points[edgeIdx];
    QPointF b = m_points[edgeIdx+1];
    double d = distancePointToSegment(m_edges[edgeIdx].ctrl, a, b, nullptr);
    if (d <= m_curveRemovalTolerance) {
        m_edges[edgeIdx].curved = false;
        if (m_edges[edgeIdx].handle) {
            m_scene->removeItem(m_edges[edgeIdx].handle);
            delete m_edges[edgeIdx].handle;
            m_edges[edgeIdx].handle = nullptr;
        }
        updatePath();
    }
}

void CustomPolygonView::rebuildVertexHandles() {
    deleteVertexHandles();
    int count = m_points.size();
    if (count >= 2 && m_points.last() == m_points.first()) count -= 1;
    for (int i = 0; i < count; ++i) {
        auto* h = new VertexHandle(this, i, m_points[i], kVertexHandleRadius);
        m_scene->addItem(h);
        connect(h, &VertexHandle::moved, this, &CustomPolygonView::onHandleMoved);
        connect(h, &VertexHandle::addRequested, this, &CustomPolygonView::onHandleAddRequested);
        connect(h, &VertexHandle::deleteRequested, this, &CustomPolygonView::onHandleDeleteRequested);
        m_vertexHandles.push_back(h);
    }
}

void CustomPolygonView::deleteVertexHandles() {
    for (auto* h : m_vertexHandles) {
        if (h) {
            m_scene->removeItem(h);
            delete h;
        }
    }
    m_vertexHandles.clear();
}

void CustomPolygonView::rebuildEdgeHandles() {
    for (auto& e : m_edges) {
        if (e.handle) {
            m_scene->removeItem(e.handle);
            delete e.handle;
            e.handle = nullptr;
        }
    }
    for (int i = 0; i < m_edges.size(); ++i) {
        if (!m_edges[i].curved) continue;
        QPointF a = m_points[i];
        QPointF b = m_points[i+1];
        if (!m_canvasRect.contains(m_edges[i].ctrl))
            m_edges[i].ctrl = (a + b) * 0.5;
        auto* h = new EdgeControlHandle(this, i, m_edges[i].ctrl, kEdgeCtrlRadius);
        m_edges[i].handle = h;
        m_scene->addItem(h);
        connect(h, &EdgeControlHandle::moved, this, &CustomPolygonView::onEdgeCtrlMoved);
        connect(h, &EdgeControlHandle::removeCurve, this, &CustomPolygonView::onEdgeCtrlRemove);
    }
}

void CustomPolygonView::deleteEdgeHandles() {
    for (auto& e : m_edges) {
        if (e.handle) {
            m_scene->removeItem(e.handle);
            delete e.handle;
            e.handle = nullptr;
        }
    }
}

void CustomPolygonView::onHandleMoved(int idx, QPointF centerPos) {
    if (idx < 0) return;
    int uniqueCount = m_points.size();
    bool closedDup = (uniqueCount >= 2 && m_points.last() == m_points.first());
    if (closedDup) uniqueCount -= 1;
    if (idx >= uniqueCount) return;

    m_points[idx] = centerPos;
    if (closedDup && idx == 0) m_points.last() = m_points.first();

    ensureEdgeVector();
    rebuildEdgeHandles();
    updatePath();
}

void CustomPolygonView::onHandleAddRequested(int idx, QPointF centerPos) {
    if (idx < 0) return;
    int uniqueCount = m_points.size();
    bool closedDup = (uniqueCount >= 2 && m_points.last() == m_points.first());
    if (closedDup) uniqueCount -= 1;
    if (idx >= uniqueCount) return;

    bool wasClosed = m_isClosed;
    if (wasClosed) {
        if (m_points.last() == m_points.first()) m_points.pop_back();
        m_isClosed = false;
    }
    m_points.insert(idx + 1, centerPos);
    if (wasClosed) {
        m_points.push_back(m_points.first());
        m_isClosed = true;
    }

    ensureEdgeVector();
    rebuildVertexHandles();
    rebuildEdgeHandles();
    updatePath();
    emit edgesChanged(edgesCount());
}

void CustomPolygonView::onHandleDeleteRequested(int idx) {
    int uniqueCount = m_points.size();
    bool closedDup = (uniqueCount >= 2 && m_points.last() == m_points.first());
    if (closedDup) uniqueCount -= 1;
    if (idx < 0 || idx >= uniqueCount) return;

    bool wasClosed = m_isClosed;
    if (wasClosed) {
        if (m_points.last() == m_points.first()) m_points.pop_back();
        m_isClosed = false;
    }
    m_points.remove(idx);

    if (m_points.size() < 3) {
        m_isClosed = false;
    } else if (wasClosed) {
        if (m_points.first() != m_points.last())
            m_points.push_back(m_points.first());
        m_isClosed = true;
    }

    ensureEdgeVector();
    rebuildVertexHandles();
    rebuildEdgeHandles();
    updatePath();
    emit edgesChanged(edgesCount());
}

void CustomPolygonView::onEdgeCtrlMoved(int edgeIdx, QPointF pos) {
    if (edgeIdx < 0 || edgeIdx >= m_edges.size()) return;
    m_edges[edgeIdx].curved = true;
    m_edges[edgeIdx].ctrl = pos;
    updatePath();
}

void CustomPolygonView::onEdgeCtrlRemove(int edgeIdx) {
    if (edgeIdx < 0 || edgeIdx >= m_edges.size()) return;
    if (m_edges[edgeIdx].handle) {
        m_scene->removeItem(m_edges[edgeIdx].handle);
        delete m_edges[edgeIdx].handle;
        m_edges[edgeIdx].handle = nullptr;
    }
    m_edges[edgeIdx].curved = false;
    updatePath();
}

// 5) Draw background (shadow + grid) in DEVICE space so they stay constant on screen
void CustomPolygonView::drawBackground(QPainter* p, const QRectF& rect) {
    QGraphicsView::drawBackground(p, rect);

    // Switch to device coords
    p->save();
    p->resetTransform();

    // Fixed device rect for canvas field
    const QRectF R = m_canvasRect;

    // Soft shadow
    p->setRenderHint(QPainter::Antialiasing, true);
    for (int i = 1; i <= 8; ++i) {
        QColor sh(0,0,0, 5 + (8 - i) * 3);
        p->setPen(QPen(sh, 1));
        p->setBrush(Qt::NoBrush);
        p->drawRect(R.adjusted(-i, -i, i, i));
    }
    // Optional faint inner outline
    p->setPen(QPen(QColor(0,0,0,25), 1));
    p->setBrush(Qt::NoBrush);
    p->drawRect(R);

    // Grid (fixed pixel spacing)
    if (m_showGrid) {
        p->setRenderHint(QPainter::Antialiasing, false);
        p->setPen(Qt::NoPen);
        p->setBrush(m_gridDotColor);

        const int spacing = m_gridSpacing; // pixels
        const int left   = int(std::ceil(R.left()));
        const int top    = int(std::ceil(R.top()));
        const int right  = int(std::floor(R.right()));
        const int bottom = int(std::floor(R.bottom()));

        for (int y = top + spacing; y <= bottom - spacing; y += spacing) {
            for (int x = left + spacing; x <= right - spacing; x += spacing) {
                p->drawEllipse(QPointF(x, y), m_gridDotRadius, m_gridDotRadius);
            }
        }
    }

    p->restore();
    /*QGraphicsView::drawBackground(p, rect);
    if (!m_showGrid) return;

    p->save();
    p->setRenderHint(QPainter::Antialiasing, false);

    int left = int(std::floor(m_canvasRect.left()));
    int top  = int(std::floor(m_canvasRect.top()));
    int right = int(std::ceil(m_canvasRect.right()));
    int bottom = int(std::ceil(m_canvasRect.bottom()));

    p->setPen(Qt::NoPen);
    p->setBrush(m_gridDotColor);

    for (int y = top; y <= bottom; y += m_gridSpacing) {
        for (int x = left; x <= right; x += m_gridSpacing) {
            if (x < m_canvasRect.left() || y < m_canvasRect.top()) continue;
            p->drawEllipse(QPointF(x, y), m_gridDotRadius, m_gridDotRadius);
        }
    }
    p->restore();*/
}

// Update drawForeground() unit label and ticks (only the unit label line changed):
void CustomPolygonView::drawForeground(QPainter* p, const QRectF& rect) {
    Q_UNUSED(rect);
    if (m_pixelsPerFoot <= 0) return;

    const int t = m_rulerThickness;

    // 1) Rulers in device space (fixed on screen)
    p->save();
    p->resetTransform(); // switch to viewport coords

    const QRect vp = viewport()->rect();
    p->setRenderHint(QPainter::Antialiasing, false);

    // Background strips
    p->fillRect(QRect(0, 0, vp.width(), t), QColor(255,255,255));
    p->fillRect(QRect(0, 0, t, vp.height()), QColor(255,255,255));

    // Baselines
    p->setPen(QPen(Qt::black, 1));
    p->drawLine(t, 0, t, vp.height());
    p->drawLine(0, t, vp.width(), t);

    QFont f = p->font();
    f.setPointSize(9);
    p->setFont(f);

    // Effective pixels per displayed unit (ft/m/yd/in) including zoom
    const double ppu_effective = pixelsPerCurrentUnit() * viewScale();

    auto chooseTick = [&](double pixPerUnit)->QPair<int,int> {
        int unitsPerTick = qMax(1, int(std::ceil(8.0 / qMax(0.0001, pixPerUnit))));
        int major        = unitsPerTick * 5;
        return {unitsPerTick, major};
    };
    auto tp = chooseTick(ppu_effective);
    const int unitsPerTick  = tp.first;
    const int unitsPerMajor = tp.second;
    const int pxPerTick     = qMax(1, int(std::round(ppu_effective * unitsPerTick)));

    const char* unitLabel = "ft";
    switch (m_unit) {
    case Feet:   unitLabel = "ft"; break;
    case Meters: unitLabel = "m";  break;
    case Yards:  unitLabel = "yd"; break;
    case Inches: unitLabel = "in"; break;
    }

    // Horizontal ruler
    for (int x = t, u = 0; x <= vp.width(); x += pxPerTick, u += unitsPerTick) {
        int tick = (u % unitsPerMajor == 0) ? t - 8 : (u % (unitsPerTick*5) == 0) ? t - 6 : t - 4;
        p->drawLine(x, t, x, tick);
        if (u % unitsPerMajor == 0) {
            p->drawText(x + 2, 12, QString::number(u) + " " + unitLabel);
        }
    }
    // Vertical ruler
    for (int y = t, u = 0; y <= vp.height(); y += pxPerTick, u += unitsPerTick) {
        int tick = (u % unitsPerMajor == 0) ? t - 8 : (u % (unitsPerTick*5) == 0) ? t - 6 : t - 4;
        p->drawLine(t, y, t - (t - tick), y);
        if (u % unitsPerMajor == 0) {
            p->save();
            p->translate(10, y + 12);
            p->rotate(-90);
            p->drawText(0, 0, QString::number(u) + " " + unitLabel);
            p->restore();
        }
    }
    p->restore();

    // 2) Scene-space helpers (curve control links) — scale with content
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    for (int i = 0; i < m_edges.size(); ++i) {
        if (!m_edges[i].curved) continue;
        p->setPen(QPen(QColor("#009688"), 1, Qt::DashLine));
        p->drawLine(m_points[i], m_edges[i].ctrl);
        p->drawLine(m_edges[i].ctrl, m_points[i+1]);
    }
    p->restore();
}
/*void CustomPolygonView::drawForeground(QPainter* p, const QRectF& rect) {
    Q_UNUSED(rect);
    if (m_pixelsPerFoot <= 0) return;

    const int t = m_rulerThickness;
    const QRect vp = viewport()->rect();

    p->save();
    p->setRenderHint(QPainter::Antialiasing, false);

    // Ruler backgrounds
    p->fillRect(QRect(0, 0, vp.width(), t), QColor(255,255,255));
    p->fillRect(QRect(0, 0, t, vp.height()), QColor(255,255,255));

    // Baselines
    p->setPen(QPen(Qt::black, 1));
    p->drawLine(t, 0, t, vp.height());
    p->drawLine(0, t, vp.width(), t);

    QFont f = p->font();
    f.setPointSize(9);
    p->setFont(f);

    double ppu = pixelsPerCurrentUnit();
    auto chooseTick = [&](double pixPerUnit)->QPair<int,int> {
        // Aim for ~8 px minor ticks
        int unitsPerTick = qMax(1, int(std::ceil(8.0 / qMax(0.0001, pixPerUnit))));
        int major = unitsPerTick * 5;
        return {unitsPerTick, major};
    };
    auto tp = chooseTick(ppu);
    const int unitsPerTick  = tp.first;
    const int unitsPerMajor = tp.second;
    const int pxPerTick  = qMax(1, int(std::round(ppu * unitsPerTick)));
    QString unitLabel = (m_unit == Feet) ? "ft" : "m";

    // Horizontal ruler
    for (int x = t, u = 0; x <= vp.width(); x += pxPerTick, u += unitsPerTick) {
        int tick = (u % unitsPerMajor == 0) ? t - 8 : (u % (unitsPerTick*5) == 0) ? t - 6 : t - 4;
        p->drawLine(x, t, x, tick);
        if (u % unitsPerMajor == 0) {
            QString txt = QString::number(u) + " " + unitLabel;
            p->drawText(x + 2, 12, txt);
        }
    }
    // Vertical ruler
    for (int y = t, u = 0; y <= vp.height(); y += pxPerTick, u += unitsPerTick) {
        int tick = (u % unitsPerMajor == 0) ? t - 8 : (u % (unitsPerTick*5) == 0) ? t - 6 : t - 4;
        p->drawLine(t, y, tick, y);
        if (u % unitsPerMajor == 0) {
            QString txt = QString::number(u) + " " + unitLabel;
            p->save();
            p->translate(10, y + 12);
            p->rotate(-90);
            p->drawText(0, 0, txt);
            p->restore();
        }
    }

    // Auxiliary curve handles
    p->setRenderHint(QPainter::Antialiasing, true);
    for (int i = 0; i < m_edges.size(); ++i) {
        if (!m_edges[i].curved) continue;
        QPointF a = m_points[i];
        QPointF b = m_points[i+1];
        QPointF c = m_edges[i].ctrl;
        p->setPen(QPen(QColor("#009688"), 1, Qt::DashLine));
        p->drawLine(a, c);
        p->drawLine(c, b);
    }

    p->restore();
}
*/
