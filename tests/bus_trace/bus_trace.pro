TARGET = bus_trace_test
include(../common.pri)

QT += xml

HEADERS += \
    $$SRC_DIR/core/BusTrace.h \
    $$SRC_DIR/core/Backend.h \
    $$SRC_DIR/core/MeasurementSetup.h

SOURCES += \
    BusTraceTest.cpp \
    BackendStub.cpp \
    ../support/LogStub.cpp \
    $$SRC_DIR/core/BusTrace.cpp \
    $$SRC_DIR/core/BusMessage.cpp \
    $$SRC_DIR/core/TraceFileWriter.cpp \
    $$SRC_DIR/core/TraceLineFormat.cpp \
    $$SRC_DIR/db/model/CanDbMessage.cpp \
    $$SRC_DIR/db/model/CanDbSignal.cpp
