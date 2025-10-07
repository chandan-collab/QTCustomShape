#include "ShapeSelectorDialog.h"
#include "ShapeGraphicsViews.h"
#include "ORTDexiNedDetect.h"
#include "OpenCVPolygonDetect.h" // your improved fill-holes version

#include <QApplication>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFileDialog>
#include <QPixmap>
#include <QLabel>
#include <QPainter>
#include <QStyleOption>
#include <QRandomGenerator>
#include <QRadioButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
#include <QListWidget>
#include <QGroupBox>
#include <QComboBox>
#include <QToolButton>
#include <QSlider>
#include <QButtonGroup>
#include <QPushButton>
#include <QDebug>
#include <qmessagebox.h>

#define GROUP_BOX_STYLE \
"QGroupBox { font-weight:600; border:1px solid #bdbdbd; border-radius:6px; background:#f5f5f5; margin-top:20px; }" \
    "QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top center; padding:2px 10px; background:#d0d0d0; color:#202020; border:1px solid #a0a0a0; border-radius:4px;}"

    // ---------------- Simple image -> outer polygon fallback "model" ----------------
    namespace {

    // Grayscale conversion
    QImage toGray(const QImage& src) {
        return src.convertToFormat(QImage::Format_Grayscale8);
    }

    // Otsu threshold
    int otsuThreshold(const QImage& g8) {
        if (g8.isNull()) return 127;
        const int w = g8.width(), h = g8.height(), stride = g8.bytesPerLine();
        const uchar* bits = g8.bits();

        quint64 hist[256] = {0};
        for (int y=0; y<h; ++y) {
            const uchar* row = bits + y*stride;
            for (int x=0; x<w; ++x) hist[row[x]]++;
        }
        quint64 total = (quint64)w * (quint64)h;

        double sum = 0.0;
        for (int i=0; i<256; ++i) sum += i * double(hist[i]);

        quint64 wB = 0; double sumB = 0.0;
        double varMax = -1.0;
        int thresh = 127;

        for (int t=0; t<256; ++t) {
            wB += hist[t];
            if (wB == 0) continue;
            quint64 wF = total - wB;
            if (wF == 0) break;
            sumB += t * double(hist[t]);
            double mB = sumB / wB;
            double mF = (sum - sumB) / wF;
            double varBetween = double(wB) * double(wF) * (mB - mF) * (mB - mF);
            if (varBetween > varMax) { varMax = varBetween; thresh = t; }
        }
        return thresh;
    }

    // Convex hull utilities
    double cross(const QPointF& O, const QPointF& A, const QPointF& B) {
        return (A.x()-O.x())*(B.y()-O.y()) - (A.y()-O.y())*(B.x()-O.x());
    }

    QVector<QPointF> convexHull(QVector<QPointF> pts) {
        if (pts.size() < 3) return pts;
        std::sort(pts.begin(), pts.end(), [](const QPointF& a, const QPointF& b){
            if (a.x() == b.x()) return a.y() < b.y();
            return a.x() < b.x();
        });
        QVector<QPointF> H; H.reserve(pts.size()*2);
        for (const auto& p : pts) {
            while (H.size() >= 2 && cross(H[H.size()-2], H.last(), p) <= 0) H.removeLast();
            H.push_back(p);
        }
        int t = H.size()+1;
        for (int i=pts.size()-2; i>=0; --i) {
            const auto& p = pts[i];
            while (H.size() >= t && cross(H[H.size()-2], H.last(), p) <= 0) H.removeLast();
            H.push_back(p);
        }
        H.removeLast();
        return H;
    }

    // Very light "outer boundary" detector: threshold + subsample + convex hull
    QVector<QPointF> detectOuterPolygonFallback(const QImage& src) {
        if (src.isNull()) return {};
        QImage g = toGray(src);
        const int thr = otsuThreshold(g);
        const int step = qMax(4, qMin(g.width(), g.height()) / 200); // coarse grid
        QVector<QPointF> samples; samples.reserve((g.width()/step+1)*(g.height()/step+1));
        for (int y=0; y<g.height(); y+=step) {
            const uchar* row = g.constScanLine(y);
            for (int x=0; x<g.width(); x+=step) {
                if (row[x] < thr) samples.push_back(QPointF(x,y)); // dark pixel
            }
        }
        auto hull = convexHull(samples);
        if (hull.size() < 3) {
            hull = { {0,0}, {double(g.width()-1),0}, {double(g.width()-1), double(g.height()-1)}, {0,double(g.height()-1)} };
        }
        return hull;
    }

} // namespace

// ---------------- ShapeSelectorDialog ----------------

ShapeSelectorDialog::ShapeSelectorDialog(QWidget* parent)
    : QDialog(parent)
{
    buildUi();
    populatePredefinedShapes();
    onModeChanged(Standard);
}

void ShapeSelectorDialog::buildUi() {
    setWindowTitle("Select Property Shape");
    resize(1200, 760);

    auto* topLayout = new QVBoxLayout(this);
    topLayout->setContentsMargins(12, 12, 12, 12);
    topLayout->setSpacing(8);

    // Title
    auto* title = new QLabel("Select Property Shape", this);
    title->setStyleSheet("font-size: 18px; font-weight: 600");
    auto* subtitle = new QLabel("Please select the shape of your property", this);
    topLayout->addWidget(title);
    topLayout->addWidget(subtitle);

    // Tabs
    m_modeTabs = new QTabBar(this);
    m_modeTabs->setExpanding(true);
    m_modeTabs->setDocumentMode(true);
    m_modeTabs->setDrawBase(true);
    m_modeTabs->addTab("Standard");
    m_modeTabs->addTab("Custom");
    m_modeTabs->addTab("AI Enabled"); // kept to match header; can be hidden later if you remove AI page from header
    m_modeTabs->setCurrentIndex(0);
    m_modeTabs->setStyleSheet(
        "QTabBar::tab { padding:10px 16px; border:1px solid #bdbdbd; border-bottom:none; "
        "background:#f3f3f3; color:#000; min-width:180px; border-radius:0; }"
        "QTabBar::tab:selected { background:#005a9e; color:white; border-color:#005a9e; }"
        "QTabBar::tab:!selected { margin-top:2px; }"
        );
    connect(m_modeTabs, &QTabBar::currentChanged, this, &ShapeSelectorDialog::onModeChanged);
    topLayout->addWidget(m_modeTabs);

    // Top-level splitter (left list vs right content)
    m_splitter = new QSplitter(this);
    m_splitter->setOrientation(Qt::Horizontal);
    m_splitter->setCollapsible(0, false);
    m_splitter->setCollapsible(1, false);
    topLayout->addWidget(m_splitter, 1);

    // Left panel (Standard list)
    m_leftPanel = new QWidget(m_splitter);
    m_leftPanel->setMinimumWidth(260);
    auto* leftLayout = new QVBoxLayout(m_leftPanel);
    leftLayout->setContentsMargins(12, 0, 12, 12);
    leftLayout->setSpacing(8);

    m_leftLowerStack = new QStackedWidget(m_leftPanel);

    m_shapeGroupBox = new QGroupBox("Shape Category", m_leftLowerStack);
    m_shapeGroupBox->setStyleSheet(
        "QGroupBox { font-weight:600; border:1px solid #bdbdbd; border-radius:6px; "
        "background:#ffffff; margin-top:18px; }"
        "QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; "
        "left:14px; top:-4px; padding:2px 10px 2px 10px; background:#ffffff; }"
        );
    auto* shapeLayout = new QVBoxLayout(m_shapeGroupBox);
    shapeLayout->setContentsMargins(8,10,8,8);
    m_shapeList = new QListWidget(m_shapeGroupBox);
    m_shapeList->setSelectionMode(QAbstractItemView::SingleSelection);
    shapeLayout->addWidget(m_shapeList);

    m_leftBlankPage = new QWidget(m_leftLowerStack);
    m_leftLowerStack->addWidget(m_shapeGroupBox);
    m_leftLowerStack->addWidget(m_leftBlankPage);
    m_leftLowerStack->setCurrentWidget(m_shapeGroupBox);
    leftLayout->addWidget(m_leftLowerStack, 1);

#if QT_VERSION >= QT_VERSION_CHECK(5,15,0)
    connect(m_shapeList, &QListWidget::itemSelectionChanged, this, &ShapeSelectorDialog::onShapeSelected);
#else
    connect(m_shapeList, SIGNAL(itemSelectionChanged()), this, SLOT(onShapeSelected()));
#endif

    // Right stack (page area)
    m_rightStack = new QStackedWidget(m_splitter);

    // ---------------- Standard page ----------------
    m_standardPage = new QWidget(m_rightStack);
    {
        auto* stdLayout = new QVBoxLayout(m_standardPage);
        stdLayout->setContentsMargins(12, 12, 12, 12);

        auto* shapesBox = new QGroupBox("Shapes", m_standardPage);
        shapesBox->setStyleSheet(
            "QGroupBox { font-weight:600; border:1px solid #bdbdbd; border-radius:6px; "
            "background:#ffffff; margin-top:18px; }"
            "QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; "
            "left:14px; top:-4px; padding:2px 10px 2px 10px; background:#ffffff; }"
            );
        auto* shapesLayout = new QVBoxLayout(shapesBox);
        shapesLayout->setContentsMargins(8,10,8,8);
        m_previewView = new ShapePreviewView(shapesBox);
        shapesLayout->addWidget(m_previewView, 1);
        stdLayout->addWidget(shapesBox, 1);
    }
    m_rightStack->addWidget(m_standardPage);

    // ---------------- Custom page ----------------
    m_customPage = new QWidget(m_rightStack);
    {
        auto* custLayout = new QVBoxLayout(m_customPage);
        custLayout->setContentsMargins(12, 12, 12, 12);
        custLayout->setSpacing(8);

        // Toolbar
        auto* toolsBar = new QHBoxLayout();
        toolsBar->setSpacing(12);
        auto* note = new QLabel("Click to add points. Drag an edge to curve it. Double-click or click first point to close. (Ctrl+Z undo)", m_customPage);
        note->setStyleSheet("color:#333;");

        m_unitCombo = new QComboBox(m_customPage);
        m_unitCombo->addItem("Feet");   // 0
        m_unitCombo->addItem("Meters"); // 1
        m_unitCombo->addItem("Yards");  // 2
        m_unitCombo->addItem("Inches"); // 3
        connect(m_unitCombo, static_cast<void(QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
                this, &ShapeSelectorDialog::onUnitChanged);

        m_styleToggleBtn = new QToolButton(m_customPage);
        m_styleToggleBtn->setText("Style ▶");
        m_styleToggleBtn->setCheckable(true);
        m_styleToggleBtn->setChecked(true);
        connect(m_styleToggleBtn, &QToolButton::clicked, this, &ShapeSelectorDialog::toggleStylePanel);

        // AI Detect button (synchronous, no preview needed)
        auto* detectBtn = new QPushButton("AI Detect...", m_customPage);
        connect(detectBtn, &QPushButton::clicked, this, [this](){
            const QString file = QFileDialog::getOpenFileName(
                this, "Select Plan Image", QString(), "Images (*.png *.jpg *.jpeg *.bmp)");
            if (file.isEmpty()) return;

            QApplication::setOverrideCursor(Qt::WaitCursor);

            QString model = QCoreApplication::applicationDirPath() + "/models/dexined.onnx";
            QVector<QPointF> poly = detect::detectOuterPolygonORT(file, model);

            // Fallback to OpenCV-only if ORT fails
            if (poly.isEmpty()) {
                qWarning() << "[AI Detect] ORT returned empty; falling back to OpenCV pipeline.";
                poly = detect::detectOuterOpenCV(file);
            }

            QApplication::restoreOverrideCursor();

            if (poly.size() >= 3 && m_customView) {
                m_customView->setPolygonFromExternal(poly, true);
                m_modeTabs->setCurrentIndex(1);
            } else {
                QMessageBox::warning(this, "Detection failed",
                                     "Could not detect an outer boundary.\n"
                                     "Check Application Output for [ORT] / [OpenCV] logs.\n"
                                     "Try another image or adjust detection parameters.");
            }
        });

        m_closePolyBtn = new QPushButton("Close Polygon", m_customPage);
        m_clearBtn = new QPushButton("Clear", m_customPage);

        m_closePolyBtn->setStyleSheet(
            "QPushButton { background:#d9534f; color:white; border:1px solid #d9534f; "
            "padding:6px 14px; border-radius:0; font-weight:600; }"
            );
        m_clearBtn->setStyleSheet(
            "QPushButton { background:#ffffff; color:#000; border:1px solid #8a8a8a; "
            "padding:6px 14px; border-radius:0; }"
            );

        toolsBar->addWidget(note, 1);
        toolsBar->addWidget(new QLabel("Units:", m_customPage), 0);
        toolsBar->addWidget(m_unitCombo, 0);
        toolsBar->addWidget(detectBtn, 0);
        toolsBar->addWidget(m_styleToggleBtn, 0);
        toolsBar->addWidget(m_closePolyBtn, 0);
        toolsBar->addWidget(m_clearBtn, 0);

        custLayout->addLayout(toolsBar, 0);

        // Splitter (canvas + style pane)
        m_customSplitter = new QSplitter(Qt::Horizontal, m_customPage);
        m_customSplitter->setHandleWidth(6);
        m_customView = new CustomPolygonView(m_customSplitter);
        m_customView->setMinimumWidth(600);

        // Style panel
        m_stylePanel = new QWidget(m_customSplitter);
        auto* styleLayout = new QVBoxLayout(m_stylePanel);
        styleLayout->setContentsMargins(4,4,4,4);
        styleLayout->setSpacing(8);
        m_stylePanel->setMinimumWidth(220);
        m_stylePanel->setMaximumWidth(320);

        // Color group
        m_colorGroup = new QGroupBox("Color", m_stylePanel);
        m_colorGroup->setStyleSheet(GROUP_BOX_STYLE);
        auto* colorLayout = new QHBoxLayout(m_colorGroup);
        colorLayout->setContentsMargins(8,10,8,8);
        auto addColor = [&](const QColor& c){
            auto* btn = new QToolButton(m_colorGroup);
            btn->setCheckable(true);
            btn->setAutoExclusive(true);
            btn->setFixedSize(26,26);
            btn->setStyleSheet(QString(
                                   "QToolButton { border:1px solid #666; background:%1; } "
                                   "QToolButton:checked { border:2px solid #005a9e; }").arg(c.name()));
            btn->setProperty("color", c);
            if (m_colorButtons.isEmpty()) { btn->setChecked(true); m_currentColor = c; }
            connect(btn, &QToolButton::clicked, this, &ShapeSelectorDialog::onPenColorClicked);
            m_colorButtons.push_back(btn);
            colorLayout->addWidget(btn);
        };
        addColor(Qt::blue); addColor(Qt::red); addColor(Qt::green); addColor(Qt::black); addColor(QColor(255,140,0));
        colorLayout->addStretch(1);
        styleLayout->addWidget(m_colorGroup);

        // Pen Style group (4 options only)
        m_penStyleGroup = new QGroupBox("Pen Style", m_stylePanel);
        m_penStyleGroup->setStyleSheet(GROUP_BOX_STYLE);
        auto* penStyleLayout = new QVBoxLayout(m_penStyleGroup);
        penStyleLayout->setContentsMargins(8,10,8,8);
        m_penStyleButtons = new QButtonGroup(this);
        m_penStyleButtons->setExclusive(true);

        struct StyleInfo { QString text; Qt::PenStyle style; };
        const QList<StyleInfo> styles = {
            {"Solid",    Qt::SolidLine},
            {"Dash",     Qt::DashLine},
            {"Dot",      Qt::DotLine},
            {"Dash-Dot", Qt::DashDotLine}
        };

        int id = 0;
        for (const auto& s : styles) {
            auto* rb = new QRadioButton(s.text, m_penStyleGroup);
            if (id == 0) rb->setChecked(true);
            penStyleLayout->addWidget(rb);
            m_penStyleButtons->addButton(rb, id);
            ++id;
        }
        connect(m_penStyleButtons, &QButtonGroup::idClicked,
                this, &ShapeSelectorDialog::onPenStyleRadio);
        styleLayout->addWidget(m_penStyleGroup);

        // Pen Width
        m_penWidthGroup = new QGroupBox("Pen Width", m_stylePanel);
        m_penWidthGroup->setStyleSheet(GROUP_BOX_STYLE);
        auto* widthLayout = new QVBoxLayout(m_penWidthGroup);
        widthLayout->setContentsMargins(8,10,8,8);
        m_penWidthSlider = new QSlider(Qt::Horizontal, m_penWidthGroup);
        m_penWidthSlider->setRange(1, 30);
        m_penWidthSlider->setValue(3);
        m_penWidthSlider->setTickInterval(1);
        m_penWidthSlider->setTickPosition(QSlider::TicksBelow);
        widthLayout->addWidget(m_penWidthSlider);
        styleLayout->addWidget(m_penWidthGroup);
        styleLayout->addStretch(1);

        connect(m_penWidthSlider, &QSlider::valueChanged, this, &ShapeSelectorDialog::onPenWidthChanged);

        m_customSplitter->addWidget(m_customView);
        m_customSplitter->addWidget(m_stylePanel);
        m_customSplitter->setStretchFactor(0, 1);
        m_customSplitter->setStretchFactor(1, 0);
        m_customSplitter->setSizes({ width() - 260 - 60, 260 });

        custLayout->addWidget(m_customSplitter, 1);

        connect(m_clearBtn, &QPushButton::clicked, m_customView, &CustomPolygonView::clearCanvas);
        connect(m_closePolyBtn, &QPushButton::clicked, m_customView, &CustomPolygonView::closePolygon);
        connect(m_customView, &CustomPolygonView::closedChanged, this, &ShapeSelectorDialog::onClosedChanged);
    }
    m_rightStack->addWidget(m_customPage);

    // ---------------- AI page (kept to satisfy header; can be removed if header is changed) ----------------
    m_aiPage = new QWidget(m_rightStack);
    {
        auto* aiLayoutOuter = new QVBoxLayout(m_aiPage);
        aiLayoutOuter->setContentsMargins(12, 12, 12, 12);
        aiLayoutOuter->setSpacing(8);

        auto* topRow = new QHBoxLayout();
        topRow->setSpacing(12);

        auto* leftBox = new QGroupBox("Shape Category", m_aiPage);
        leftBox->setStyleSheet(
            "QGroupBox { font-weight:600; border:1px solid #bdbdbd; border-radius:6px; "
            "background:#ffffff; margin-top:18px; }"
            "QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; "
            "left:14px; top:-4px; padding:2px 10px 2px 10px; background:#ffffff; }"
            );
        auto* leftBoxLayout = new QVBoxLayout(leftBox);
        leftBoxLayout->setContentsMargins(8,10,8,8);

        auto* aiTopBar = new QHBoxLayout();
        aiTopBar->setSpacing(8);
        m_uploadBtn = new QPushButton("Upload", leftBox);
        m_aiClearBtn = new QPushButton("Clear", leftBox);
        aiTopBar->addStretch(1);
        aiTopBar->addWidget(m_uploadBtn, 0);
        aiTopBar->addWidget(m_aiClearBtn, 0);
        leftBoxLayout->addLayout(aiTopBar);

        m_aiImageLabel = new QLabel(leftBox);
        m_aiImageLabel->setAlignment(Qt::AlignCenter);
        m_aiImageLabel->setText("No image uploaded.");
        m_aiImageLabel->setMinimumSize(240, 240);
        m_aiImageLabel->setStyleSheet("background:#fafafa; border:1px dashed #ccc;");
        m_aiImageLabel->setScaledContents(true);
        leftBoxLayout->addWidget(m_aiImageLabel, 1);

        auto* rightBox = new QGroupBox("Shapes", m_aiPage);
        rightBox->setStyleSheet(
            "QGroupBox { font-weight:600; border:1px solid #bdbdbd; border-radius:6px; "
            "background:#ffffff; margin-top:18px; }"
            "QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; "
            "left:14px; top:-4px; padding:2px 10px 2px 10px; background:#ffffff; }"
            );
        auto* rightBoxLayout = new QVBoxLayout(rightBox);
        rightBoxLayout->setContentsMargins(8,10,8,8);
        m_aiShapePreview = new ShapePreviewView(rightBox);
        rightBoxLayout->addWidget(m_aiShapePreview, 1);

        topRow->addWidget(leftBox, 1);
        topRow->addWidget(rightBox, 3);
        aiLayoutOuter->addLayout(topRow, 1);

        connect(m_uploadBtn, &QPushButton::clicked, this, &ShapeSelectorDialog::onUploadClicked);
        connect(m_aiClearBtn, &QPushButton::clicked, this, &ShapeSelectorDialog::onAIClearClicked);
    }
    m_rightStack->addWidget(m_aiPage);

    // Footer
    auto* footer = new QHBoxLayout();
    footer->setContentsMargins(0,0,0,0);
    footer->addWidget(new QLabel(
                          "Note: The side marked as \"1\" should be thought of as the \"Property Facing Side\".", this), 1);
    auto* nextBtn = new QPushButton("Next >", this);
    auto* cancelBtn = new QPushButton("Cancel", this);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(nextBtn, &QPushButton::clicked, this, &QDialog::accept);
    footer->addWidget(nextBtn);
    footer->addWidget(cancelBtn);
    topLayout->addLayout(footer);

    // Splitter initial sizing
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setSizes({ 320, width() - 320 });

    // Initialize styling defaults (Custom)
    onPenStyleRadio(0);
    onPenWidthChanged(m_penWidthSlider->value());
    onPenColorClicked();
    onClosedChanged(false);
}

void ShapeSelectorDialog::populatePredefinedShapes() {
    m_shapeList->clear();
    const QStringList names = {
        "Rectangular Shape (Samaayata Chaturbhuja)",
        "Square Shape (Vargakara)",
        "Left Parallelogram Shape (Vishamaayata Chaturbhuja)",
        "Right Parallelogram Shape (Vishamaayata Chaturbhuja)",
        "Left Rhombus Shape (Vishamaayata Chaturbhuja)",
        "Right Rhombus Shape (Vishamaayata Chaturbhuja)",
        "Cow's Mouth Shape (Goumukhi Shape)",
        "Lion's Mouth Shape (Simhamukhi Shape)"
    };
    for (const auto& n : names) m_shapeList->addItem(new QListWidgetItem(n));
    if (m_shapeList->count() > 0) {
        m_shapeList->setCurrentRow(0);
        onShapeSelected();
    }
}

void ShapeSelectorDialog::onModeChanged(int index) {
    bool isStandard = (index == Standard);
    bool isCustom   = (index == Custom);
    bool isAI       = (index == AIEnabled);

    if (isStandard) {
        m_leftPanel->setVisible(true);
        m_leftLowerStack->setCurrentWidget(m_shapeGroupBox);
        m_rightStack->setCurrentWidget(m_standardPage);
        m_splitter->setSizes({ qMax(260, m_leftPanel->width()), width() - qMax(260, m_leftPanel->width()) });
    } else if (isCustom) {
        m_leftPanel->setVisible(false);
        m_rightStack->setCurrentWidget(m_customPage);
        m_splitter->setSizes({ 0, 1 });
        // Keep existing polygon (do not clear)
    } else if (isAI) {
        m_leftPanel->setVisible(false);
        m_rightStack->setCurrentWidget(m_aiPage);
        m_splitter->setSizes({ 0, 1 });
    }
}

void ShapeSelectorDialog::onShapeSelected() {
    auto* item = m_shapeList->currentItem();
    if (!item) return;
    const QString name = item->text();
    const QPolygonF poly = makeShapePolygon(name);
    m_previewView->showPolygon(poly);
}

QPolygonF ShapeSelectorDialog::makeShapePolygon(const QString& name) const {
    if (name.startsWith("Rectangular")) {
        return QPolygonF({ {-80,-50}, {80,-50}, {80,50}, {-80,50} });
    }
    if (name.startsWith("Square")) {
        return QPolygonF({ {-70,-70}, {70,-70}, {70,70}, {-70,70} });
    }
    if (name.startsWith("Left Parallelogram")) {
        return QPolygonF({ {-90,-50}, {70,-50}, {90,50}, {-70,50} });
    }
    if (name.startsWith("Right Parallelogram")) {
        return QPolygonF({ {-90,50}, {70,50}, {90,-50}, {-70,-50} });
    }
    if (name.startsWith("Left Rhombus")) {
        return QPolygonF({ {0,-80}, {80,0}, {0,80}, {-80,0} });
    }
    if (name.startsWith("Right Rhombus")) {
        return QPolygonF({ {0,-80}, {80,0}, {0,80}, {-80,0} });
    }
    if (name.startsWith("Cow's Mouth")) {
        return QPolygonF({ {-80,60}, {0,-60}, {80,60}, {0,30} });
    }
    if (name.startsWith("Lion's Mouth")) {
        return QPolygonF({ {-60,60}, {0,-60}, {60,60}, {20,30}, {-20,30} });
    }
    return QPolygonF({ {-50,-50}, {50,-50}, {50,50}, {-50,50} });
}

void ShapeSelectorDialog::onUploadClicked() {
    const QString file = QFileDialog::getOpenFileName(
        this, "Select Image", QString(), "Images (*.png *.jpg *.jpeg *.bmp)");
    if (file.isEmpty()) return;

    QPixmap px(file);
    if (!px.isNull()) {
        m_aiImageLabel->setPixmap(px);
        m_aiImageLabel->setText("");
    } else {
        m_aiImageLabel->setPixmap(QPixmap());
        m_aiImageLabel->setText("Failed to load image.");
    }

    // Demo polygon in AI preview (optional)
    QPolygonF aiPoly({ {-80,-60}, {40,-60}, {80,20}, {0,60}, {-80,20} });
    if (m_aiShapePreview) m_aiShapePreview->showPolygon(aiPoly);
}

void ShapeSelectorDialog::onAIClearClicked() {
    if (m_aiImageLabel) {
        m_aiImageLabel->setPixmap(QPixmap());
        m_aiImageLabel->setText("No image uploaded.");
    }
    if (m_aiShapePreview) m_aiShapePreview->clear();
}

void ShapeSelectorDialog::onClosedChanged(bool closed) {
    updateCloseButtonStyle(closed);
}

void ShapeSelectorDialog::updateCloseButtonStyle(bool closed) {
    if (!m_closePolyBtn) return;
    if (closed) {
        m_closePolyBtn->setText("Closed");
        m_closePolyBtn->setEnabled(false);
        m_closePolyBtn->setStyleSheet(
            "QPushButton { background:#28a745; color:white; border:1px solid #28a745; "
            "padding:6px 14px; border-radius:0; font-weight:600; }"
            );
    } else {
        m_closePolyBtn->setText("Close Polygon");
        m_closePolyBtn->setEnabled(true);
        m_closePolyBtn->setStyleSheet(
            "QPushButton { background:#d9534f; color:white; border:1px solid #d9534f; "
            "padding:6px 14px; border-radius:0; font-weight:600; }"
            );
    }
}

// ---- Style interactions ----
void ShapeSelectorDialog::onPenColorClicked() {
    auto* btn = qobject_cast<QToolButton*>(sender());
    if (!btn) {
        if (!m_colorButtons.isEmpty()) btn = m_colorButtons.first();
        else return;
    }
    QColor c = btn->property("color").value<QColor>();
    if (!c.isValid()) return;
    m_currentColor = c;
    if (m_customView) m_customView->setPenColor(c);
}

void ShapeSelectorDialog::onPenStyleRadio(int id) {
    if (!m_customView) return;
    Qt::PenStyle style = Qt::SolidLine;
    switch (id) {
    case 0: style = Qt::SolidLine;    break;
    case 1: style = Qt::DashLine;     break;
    case 2: style = Qt::DotLine;      break;
    case 3: style = Qt::DashDotLine;  break;
    default: style = Qt::SolidLine;   break;
    }
    m_customView->setPenStyle(style);
}

void ShapeSelectorDialog::onPenWidthChanged(int value) {
    if (m_customView) m_customView->setPenWidth(value);
}

void ShapeSelectorDialog::toggleStylePanel() {
    m_styleVisible = !m_styleVisible;
    if (m_stylePanel) m_stylePanel->setVisible(m_styleVisible);
    if (m_styleToggleBtn) m_styleToggleBtn->setText(m_styleVisible ? "Style ▶" : "Style ◀");

    if (!m_customSplitter) return;
    int total = m_customSplitter->width();
    if (total <= 0) return;

    if (m_styleVisible) {
        int panel = 260;
        panel = std::clamp(panel, 220, 320);
        int view  = std::max(600, total - panel);
        if (view + panel > total) {
            panel = std::min(panel, total - 600);
            view = total - panel;
        }
        m_customSplitter->setSizes({view, panel});
    } else {
        m_customSplitter->setSizes({total, 0});
    }
}

void ShapeSelectorDialog::onUnitChanged(int idx) {
    if (!m_customView) return;
    switch (idx) {
    case 0: m_customView->setUnit(CustomPolygonView::Feet);   break;
    case 1: m_customView->setUnit(CustomPolygonView::Meters); break;
    case 2: m_customView->setUnit(CustomPolygonView::Yards);  break;
    case 3: m_customView->setUnit(CustomPolygonView::Inches); break;
    default: m_customView->setUnit(CustomPolygonView::Feet);  break;
    }
}
