TARGET = can_expression_test
include(../common.pri)

SOURCES += \
    CanExpressionTest.cpp \
    $$SRC_DIR/core/CanExpression.cpp \
    $$SRC_DIR/core/BusMessage.cpp
