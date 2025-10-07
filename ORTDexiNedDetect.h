#pragma once
#include <QVector>
#include <QPointF>
#include <QString>

namespace detect {

// Detect outer polygon using a pretrained edge-detector (DexiNed/HED) through ONNX Runtime.
// - modelPath: path to .onnx (e.g., "models/dexined.onnx")
// Returns empty on failure.
QVector<QPointF> detectOuterPolygonORT(const QString& imagePath, const QString& modelPath);

} // namespace detect
