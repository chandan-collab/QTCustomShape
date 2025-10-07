#include "OpenCVPolygonDetect.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <vector>
#include <algorithm>
#include <cmath>

namespace detect {

// Tunables (tweak if needed)
static constexpr int    kMaxSide        = 1800;     // downscale longest side to this
static constexpr double kEpsPerimeter   = 0.005;    // approxPolyDP epsilon as fraction of perimeter (0.003..0.010)
static constexpr float  kSnapDeg        = 7.0f;     // snap near 0/90 degrees
static constexpr float  kColinearTolPx  = 1.5f;     // drop vertex if this close to line
static constexpr float  kMinEdgeLenPx   = 6.0f;     // drop very short edges

// Combine Otsu + adaptive (conservative union)
static void toBinary(const cv::Mat& gray, cv::Mat& bw) {
    cv::Mat blur; cv::GaussianBlur(gray, blur, cv::Size(5,5), 0);

    cv::Mat otsu;
    cv::threshold(blur, otsu, 0, 255, cv::THRESH_BINARY | cv::THRESH_OTSU);

    // Ensure “ink” is white
    if (cv::mean(otsu)[0] < 127) cv::bitwise_not(otsu, otsu);

    cv::Mat adapt;
    cv::adaptiveThreshold(blur, adapt, 255,
                          cv::ADAPTIVE_THRESH_MEAN_C, cv::THRESH_BINARY, 31, -5);
    if (cv::mean(adapt)[0] < 127) cv::bitwise_not(adapt, adapt);

    // Conservative: union of both
    bw = otsu | adapt;

    // Light open to drop tiny dots
    cv::morphologyEx(bw, bw, cv::MORPH_OPEN,
                     cv::getStructuringElement(cv::MORPH_RECT, {3,3}),
                     cv::Point(-1,-1), 1);
}

// Bridge broken strokes only along their principal directions (H/V), keep bays
static void orientedClose(cv::Mat& bw) {
    int m = std::max(bw.cols, bw.rows);
    // small kernels (~0.3% of side), odd sizes, clamped
    int k = std::max(3, std::min(9, int(std::round(0.003 * m))));
    if ((k & 1) == 0) k += 1;

    cv::Mat hClosed, vClosed;
    cv::morphologyEx(bw, hClosed, cv::MORPH_CLOSE,
                     cv::getStructuringElement(cv::MORPH_RECT, {k,1}), cv::Point(-1,-1), 1);
    cv::morphologyEx(bw, vClosed, cv::MORPH_CLOSE,
                     cv::getStructuringElement(cv::MORPH_RECT, {1,k}), cv::Point(-1,-1), 1);

    cv::bitwise_or(hClosed, vClosed, bw);
}

// Fill only true interior holes (won’t destroy open bays)
static void fillInteriorHoles(cv::Mat& bw /* 0/255, white foreground */) {
    // Flood-fill the background from outside
    cv::Mat inv = 255 - bw;
    cv::Mat padded;
    cv::copyMakeBorder(inv, padded, 1,1,1,1, cv::BORDER_CONSTANT, 0);
    cv::floodFill(padded, cv::Point(0,0), 255);
    cv::Mat flood = padded(cv::Rect(1,1,inv.cols, inv.rows)).clone();
    cv::bitwise_not(flood, flood); // now flood==1 only for interior holes
    bw |= flood;
}

static inline void snapHV(std::vector<cv::Point2f>& pts, float snapDeg = kSnapDeg) {
    if (pts.size() < 2) return;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        auto& a = pts[i];
        auto& b = pts[i + 1];
        float dx = b.x - a.x, dy = b.y - a.y;
        float ang = std::abs(std::atan2(dy, dx)) * 180.0f / float(CV_PI);
        if (std::abs(ang - 0.0f) <= snapDeg || std::abs(ang - 180.0f) <= snapDeg) {
            b.y = a.y; // horizontal
        } else if (std::abs(ang - 90.0f) <= snapDeg) {
            b.x = a.x; // vertical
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

QVector<QPointF> detectOuterOpenCV(const QString& filePath) {
    QVector<QPointF> empty;

    cv::Mat im = cv::imread(filePath.toStdString(), cv::IMREAD_GRAYSCALE);
    if (im.empty()) return empty;

    // Optional downscale to stabilize thresholds and speed
    if (std::max(im.cols, im.rows) > kMaxSide) {
        double s = double(kMaxSide) / double(std::max(im.cols, im.rows));
        cv::resize(im, im, {}, s, s, cv::INTER_AREA);
    }

    // 1) Robust binarization (union of Otsu + adaptive)
    cv::Mat bw;
    toBinary(im, bw);

    // 2) Gap bridging with oriented closings only (keeps open bays/door recesses)
    orientedClose(bw);

    // 3) Fill interior holes (not bays connected to outside)
    fillInteriorHoles(bw);

    // 4) External contour only
    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(bw, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    if (contours.empty()) return empty;

    auto bestIt = std::max_element(contours.begin(), contours.end(),
                                   [](const auto& a, const auto& b) {
                                       return std::fabs(cv::contourArea(a)) < std::fabs(cv::contourArea(b));
                                   });
    const auto& best = *bestIt;

    // 5) Polygon approximation
    double perim = cv::arcLength(best, true);
    double eps   = std::max(1.0, kEpsPerimeter * perim);
    std::vector<cv::Point> approx;
    cv::approxPolyDP(best, approx, eps, true);

    // 6) Snap & clean
    std::vector<cv::Point2f> poly;
    poly.reserve(approx.size());
    for (auto& p : approx) poly.emplace_back(float(p.x), float(p.y));

    snapHV(poly);
    dropColinearAndShort(poly);

    // Output (closed)
    QVector<QPointF> out;
    out.reserve(int(poly.size()) + 1);
    for (auto& p : poly) out.push_back(QPointF(p.x, p.y));
    if (!out.isEmpty() && out.first() != out.last()) out.push_back(out.first());
    return out;
}

} // namespace detect
