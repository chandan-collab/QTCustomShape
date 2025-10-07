QT += core widgets webenginewidgets
CONFIG += c++17 console

VCPKG_ROOT = E:/projects/Test_qt/Test/Test/vcpkg

# Include paths for both OpenCV and ONNX Runtime
INCLUDEPATH += $$VCPKG_ROOT/installed/x64-windows/include/opencv4 \
               $$VCPKG_ROOT/installed/x64-windows/include

win32:CONFIG(release, debug|release) {
    LIBS += -L$$VCPKG_ROOT/installed/x64-windows/lib \
            -lopencv_world4 \
            -lonnxruntime
}
win32:CONFIG(debug, debug|release) {
    LIBS += -L$$VCPKG_ROOT/installed/x64-windows/debug/lib \
            -lopencv_world4d \
            -lonnxruntime
}

SOURCES += \
#    HtmlViewer.cpp \
    # CustomHandles.cpp \
    # CustomPolygonModel.cpp \
    # CustomPolygonView.cpp \
    ORTDexiNedDetect.cpp \
    OpenCVPolygonDetect.cpp \
    ShapeGraphicsViews.cpp \
    ShapeSelectorDialog.cpp \
    main.cpp

HEADERS += \
#    HtmlViewer.h \
    # CustomHandles.h \
    # CustomPolygonModel.h \
    # CustomPolygonView.h \
    ORTDexiNedDetect.h \
    OpenCVPolygonDetect.h \
    ShapeGraphicsViews.h \
    ShapeSelectorDialog.h


