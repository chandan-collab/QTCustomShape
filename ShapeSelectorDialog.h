#pragma once

#include <QDialog>
#include <QSplitter>
#include <QListWidget>
#include <QStackedWidget>
#include <QPushButton>
#include <QLabel>
#include <QGroupBox>
#include <QTabBar>
#include <QComboBox>
#include <QSlider>
#include <QToolButton>
#include <QButtonGroup>
#include <QFrame>
#include "ShapeGraphicsViews.h"

class ShapeSelectorDialog : public QDialog {
    Q_OBJECT
public:
    explicit ShapeSelectorDialog(QWidget* parent = nullptr);

private slots:
    void onModeChanged(int index);
    void onShapeSelected();
    void onUploadClicked();
    void onAIClearClicked();
    void onClosedChanged(bool closed);

    // Style control slots
    void onPenColorClicked();
    void onPenStyleRadio(int id);
    void onPenWidthChanged(int value);
    void toggleStylePanel();
    void onUnitChanged(int idx);

private:
    enum Mode { Standard = 0, Custom = 1, AIEnabled = 2 };

    void buildUi();
    void populatePredefinedShapes();
    QPolygonF makeShapePolygon(const QString& name) const;
    void updateCloseButtonStyle(bool closed);

    void createPenStylePreviews();
    QPixmap makePenPreview(Qt::PenStyle style, int w = 90, int h = 14);

    QSplitter* m_splitter = nullptr;
    QWidget* m_centerContainer = nullptr;

    QTabBar* m_modeTabs = nullptr;

    // Left panel (Standard)
    QWidget* m_leftPanel = nullptr;
    int m_savedLeftWidth = 300;
    QStackedWidget* m_leftLowerStack = nullptr;
    QGroupBox* m_shapeGroupBox = nullptr;
    QWidget* m_leftBlankPage = nullptr;

    QListWidget* m_shapeList = nullptr;

    // Right stack
    QStackedWidget* m_rightStack = nullptr;

    // Standard page
    QWidget* m_standardPage = nullptr;
    ShapePreviewView* m_previewView = nullptr;

    // Custom page
    QWidget* m_customPage = nullptr;
    QSplitter* m_customSplitter = nullptr;
    CustomPolygonView* m_customView = nullptr;
    QPushButton* m_clearBtn = nullptr;
    QPushButton* m_closePolyBtn = nullptr;

    // Toolbar items
    QToolButton* m_styleToggleBtn = nullptr;
    QComboBox* m_unitCombo = nullptr;

    // Style panel (in splitter)
    QWidget* m_stylePanel = nullptr;
    bool m_styleVisible = true;
    bool m_customInitialized = false;

    // Group boxes inside style panel
    QGroupBox* m_colorGroup = nullptr;
    QGroupBox* m_penStyleGroup = nullptr;
    QGroupBox* m_penWidthGroup = nullptr;

    // Pen style radio
    QButtonGroup* m_penStyleButtons = nullptr;

    // Color buttons
    QVector<QToolButton*> m_colorButtons;
    QColor m_currentColor;

    // Pen width slider
    QSlider* m_penWidthSlider = nullptr;

    // AI page
    QWidget* m_aiPage = nullptr;
    QPushButton* m_uploadBtn = nullptr;
    QPushButton* m_aiClearBtn = nullptr;
    QLabel* m_aiImageLabel = nullptr;
    ShapePreviewView* m_aiShapePreview = nullptr;
};
