#include "ORTDexiNedDetect.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <onnxruntime_cxx_api.h>

#include <QFileInfo>
#include <QDebug>

#include <vector>
#include <algorithm>
#include <cmath>
#include <array>
#include <string>
#include <sstream>

namespace detect {

// Tunables
static constexpr int    kInputSize      = 512;     // model input side (resize)
static constexpr int    kMaxSide        = 2200;    // optional pre-resize for huge images
static constexpr double kEpsPerimeter   = 0.006;   // approxPolyDP epsilon factor
static constexpr float  kSnapDeg        = 8.0f;
static constexpr float  kColinearTolPx  = 2.0f;
static constexpr float  kMinEdgeLenPx   = 8.0f;

static cv::Mat toInput(const cv::Mat& gray) {
    cv::Mat resized;
    cv::resize(gray, resized, cv::Size(kInputSize, kInputSize), 0, 0, cv::INTER_AREA);
    return resized;
}

static void edgesToMask(cv::Mat& edgeProb, cv::Mat& mask, const cv::Size& targetSize) {
    // edgeProb is 0..1 float, HxW
    cv::Mat e8;
    edgeProb.convertTo(e8, CV_8U, 255.0);

    cv::Mat bw1, bw2;
    cv::adaptiveThreshold(e8, bw1, 255, cv::ADAPTIVE_THRESH_MEAN_C, cv::THRESH_BINARY, 31, -5);
    cv::threshold(e8, bw2, 0, 255, cv::THRESH_BINARY | cv::THRESH_OTSU);
    cv::Mat bw = bw1 | bw2;

    // Size-aware dilation
    int m = std::max(bw.cols, bw.rows);
    int k = std::max(3, std::min(13, int(std::round(0.01 * m))));
    if ((k & 1) == 0) k += 1;
    cv::Mat se = cv::getStructuringElement(cv::MORPH_RECT, {k, k});
    cv::dilate(bw, bw, se, cv::Point(-1, -1), 1);
    cv::morphologyEx(bw, bw, cv::MORPH_CLOSE, cv::getStructuringElement(cv::MORPH_RECT, {3, 3}), cv::Point(-1, -1), 1);

    // Fill holes
    cv::Mat inv = 255 - bw;
    cv::Mat padded;
    cv::copyMakeBorder(inv, padded, 1, 1, 1, 1, cv::BORDER_CONSTANT, 0);
    cv::floodFill(padded, cv::Point(0, 0), 255);
    cv::Mat flood = padded(cv::Rect(1, 1, inv.cols, inv.rows)).clone();
    cv::bitwise_not(flood, flood);
    bw |= flood;

    cv::resize(bw, mask, targetSize, 0, 0, cv::INTER_NEAREST);
}

static inline void snapHV(std::vector<cv::Point2f>& pts, float snapDeg = kSnapDeg) {
    if (pts.size() < 2) return;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        auto& a = pts[i];
        auto& b = pts[i + 1];
        float dx = b.x - a.x, dy = b.y - a.y;
        float ang = std::abs(std::atan2(dy, dx)) * 180.0f / float(CV_PI);
        if (std::abs(ang - 0.0f) <= snapDeg || std::abs(ang - 180.0f) <= snapDeg) {
            b.y = a.y;
        } else if (std::abs(ang - 90.0f) <= snapDeg) {
            b.x = a.x;
        }
    }
}

static inline bool colinear(const cv::Point2f& a, const cv::Point2f& b, const cv::Point2f& c, float tolPx = kColinearTolPx) {
    cv::Point2f ac = c - a;
    float den = std::hypot(ac.x, ac.y);
    if (den < 1e-6f) return true;
    float num = std::abs((c.y - a.y) * b.x - (c.x - a.x) * b.y + c.x * a.y - c.y * a.x);
    return (num / den) <= tolPx;
}

static inline void dropColinearAndShort(std::vector<cv::Point2f>& poly, float minEdgeLen = kMinEdgeLenPx) {
    if (poly.size() < 3) return;
    std::vector<cv::Point2f> out;
    out.reserve(poly.size());
    for (size_t i = 0; i < poly.size(); ++i) {
        const auto& prev = poly[(i + poly.size() - 1) % poly.size()];
        const auto& cur  = poly[i];
        const auto& next = poly[(i + 1) % poly.size()];
        if (cv::norm(cur - prev) < minEdgeLen) continue;
        if (colinear(prev, cur, next)) continue;
        out.push_back(cur);
    }
    if (out.size() >= 3) poly.swap(out);
}

static QString shapeStr(const std::vector<int64_t>& dims) {
    QString s("[");
    for (size_t i = 0; i < dims.size(); ++i) {
        s += QString::number(dims[i]);
        if (i + 1 < dims.size()) s += ",";
    }
    s += "]";
    return s;
}

QVector<QPointF> detectOuterPolygonORT(const QString& imagePath, const QString& modelPath) {
    QVector<QPointF> empty;

    // Validate files
    if (!QFileInfo::exists(imagePath)) {
        qWarning() << "[ORT] Image not found:" << imagePath;
        return empty;
    }
    if (!QFileInfo::exists(modelPath)) {
        qWarning() << "[ORT] Model not found:" << modelPath << "(will return empty to trigger fallback)";
        return empty;
    }

    // Load image
    cv::Mat bgr = cv::imread(imagePath.toStdString(), cv::IMREAD_COLOR);
    if (bgr.empty()) {
        qWarning() << "[ORT] imread failed for" << imagePath;
        return empty;
    }
    if (std::max(bgr.cols, bgr.rows) > kMaxSide) {
        double s = double(kMaxSide) / double(std::max(bgr.cols, bgr.rows));
        cv::resize(bgr, bgr, {}, s, s, cv::INTER_AREA);
    }
    cv::Mat gray; cv::cvtColor(bgr, gray, cv::COLOR_BGR2GRAY);
    cv::Mat inGray = toInput(gray); // kInputSize x kInputSize

    // Prepare input tensor NCHW float32 (replicate gray → 3 channels)
    std::vector<float> input;
    input.resize(1 * 3 * kInputSize * kInputSize, 0.f);
    for (int y = 0; y < kInputSize; ++y) {
        const uchar* row = inGray.ptr<uchar>(y);
        for (int x = 0; x < kInputSize; ++x) {
            float v = row[x] / 255.0f;
            size_t idxR = 0 * kInputSize * kInputSize + y * kInputSize + x;
            size_t idxG = 1 * kInputSize * kInputSize + y * kInputSize + x;
            size_t idxB = 2 * kInputSize * kInputSize + y * kInputSize + x;
            input[idxR] = v; input[idxG] = v; input[idxB] = v;
        }
    }

    try {
        static Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "dexined");
        Ort::SessionOptions opts;
        opts.SetIntraOpNumThreads(1);
        opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        // CPU only, don’t load CUDA/TensorRT EPs implicitly:
        // (If you installed GPU ORT and want CPU only, nothing else to do.)

        Ort::Session session(env, modelPath.toStdWString().c_str(), opts);

        // IO names (AllocatedStringPtr in recent ORT)
        Ort::AllocatorWithDefaultOptions allocator;
        Ort::AllocatedStringPtr inNamePtr  = session.GetInputNameAllocated(0, allocator);
        Ort::AllocatedStringPtr outNamePtr = session.GetOutputNameAllocated(0, allocator);

        const std::string inName  = inNamePtr ? std::string(inNamePtr.get())  : std::string();
        const std::string outName = outNamePtr ? std::string(outNamePtr.get()) : std::string();
        if (inName.empty() || outName.empty()) {
            qWarning() << "[ORT] Empty IO names (input or output).";
            return empty;
        }
        const char* inNames[]  = { inName.c_str() };
        const char* outNames[] = { outName.c_str() };

        // Build input tensor
        std::array<int64_t, 4> inDims = { 1, 3, kInputSize, kInputSize };
        Ort::MemoryInfo memInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value inputTensor = Ort::Value::CreateTensor<float>(memInfo, input.data(), input.size(), inDims.data(), inDims.size());

        // Run
        auto outputs = session.Run(Ort::RunOptions{ nullptr }, inNames, &inputTensor, 1, outNames, 1);
        if (outputs.empty()) {
            qWarning() << "[ORT] No outputs from session.Run().";
            return empty;
        }

        Ort::Value& out = outputs[0];
        if (!out.IsTensor()) {
            qWarning() << "[ORT] Output is not a tensor.";
            return empty;
        }

        auto outInfo = out.GetTensorTypeAndShapeInfo();
        std::vector<int64_t> outDims = outInfo.GetShape();
        qDebug() << "[ORT] Output shape:" << shapeStr(outDims);

        int outN = 1, outC = 1, outH = 0, outW = 0;
        // Accept common edge-detector layouts
        if (outDims.size() == 4) {
            // Try NCHW (1,C,H,W)
            outN = int(outDims[0]);
            outC = int(outDims[1]);
            outH = int(outDims[2]);
            outW = int(outDims[3]);
        } else if (outDims.size() == 3) {
            // NHW (1,H,W)
            outN = int(outDims[0]);
            outH = int(outDims[1]);
            outW = int(outDims[2]);
        } else if (outDims.size() == 2) {
            // flattened (H*W, 1) etc. (unlikely) — reject
            qWarning() << "[ORT] Unexpected 2D output; cannot interpret.";
            return empty;
        } else {
            qWarning() << "[ORT] Unexpected output rank:" << int(outDims.size());
            return empty;
        }

        if (outN < 1 || outH <= 0 || outW <= 0) {
            qWarning() << "[ORT] Invalid output dims.";
            return empty;
        }

        const float* outData = out.GetTensorData<float>();
        if (!outData) {
            qWarning() << "[ORT] Output data pointer is null.";
            return empty;
        }

        // Build single-channel edge map (use channel 0 if multi-channel)
        cv::Mat edge(outH, outW, CV_32F, cv::Scalar(0));
        if (outDims.size() == 4 && outC >= 1) {
            // Assume contiguous NCHW
            size_t plane = size_t(outH) * size_t(outW);
            for (int y = 0; y < outH; ++y) {
                float* row = edge.ptr<float>(y);
                const float* src = outData + y * outW; // channel 0 plane
                std::copy(src, src + outW, row);
            }
        } else if (outDims.size() == 3) {
            // NHW
            for (int y = 0; y < outH; ++y) {
                float* row = edge.ptr<float>(y);
                const float* src = outData + y * outW;
                std::copy(src, src + outW, row);
            }
        } else {
            qWarning() << "[ORT] Cannot interpret output layout; aborting.";
            return empty;
        }

        // Normalize to 0..1
        double mn = 0, mx = 0; cv::minMaxLoc(edge, &mn, &mx);
        if (mx > mn) edge = (edge - float(mn)) / float(mx - mn);

        // Convert edges -> outer mask at original size
        cv::Mat mask8;
        edgesToMask(edge, mask8, gray.size());

        // External contour to polygon
        std::vector<std::vector<cv::Point>> contours;
        cv::findContours(mask8, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
        if (contours.empty()) {
            qWarning() << "[ORT] No external contour found after mask.";
            return empty;
        }

        auto bestIt = std::max_element(contours.begin(), contours.end(),
                                       [](const auto& a, const auto& b) { return std::fabs(cv::contourArea(a)) < std::fabs(cv::contourArea(b)); });
        const auto& best = *bestIt;

        double perim = cv::arcLength(best, true);
        double eps   = std::max(1.0, kEpsPerimeter * perim);
        std::vector<cv::Point> approx;
        cv::approxPolyDP(best, approx, eps, true);

        std::vector<cv::Point2f> poly;
        poly.reserve(approx.size());
        for (auto& p : approx) poly.emplace_back(float(p.x), float(p.y));

        snapHV(poly);
        dropColinearAndShort(poly);

        QVector<QPointF> outPoly; outPoly.reserve(int(poly.size()) + 1);
        for (auto& p : poly) outPoly.push_back(QPointF(p.x, p.y));
        if (!outPoly.isEmpty() && outPoly.first() != outPoly.last()) outPoly.push_back(outPoly.first());
        return outPoly;
    } catch (const Ort::Exception& ex) {
        qWarning() << "[ORT] Ort::Exception:" << ex.what();
        return empty;
    } catch (const std::exception& ex) {
        qWarning() << "[ORT] std::exception:" << ex.what();
        return empty;
    } catch (...) {
        qWarning() << "[ORT] Unknown exception.";
        return empty;
    }
}

} // namespace detect
