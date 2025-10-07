#pragma once
#include <QVector>
#include <QPointF>
#include <QString>

namespace detect {

// Returns outer-only polygon in image pixel coordinates (closed: last == first).
// Returns empty vector on failure.
QVector<QPointF> detectOuterOpenCV(const QString& filePath);

} // namespace detect
