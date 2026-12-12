/*

  Copyright (c) 2026 SJTU RoboMaster Team

  This file is part of cangaroo.

  cangaroo is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 2 of the License, or
  (at your option) any later version.

  cangaroo is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with cangaroo.  If not, see <http://www.gnu.org/licenses/>.

*/

#include <QtTest>

#include <cmath>
#include <cstring>
#include <vector>

#include "core/BusMessage.h"
#include "core/CanExpression.h"

class CanExpressionTest : public QObject
{
    Q_OBJECT

private slots:
    void integerEndiannessAndTypes();
    void floatFieldsAndNanRejection();
    void bitAndBitfieldExtraction();
    void arithmeticBitwiseAndMathFunctions();
    void robomasterRealFrames();
    void compileAndRuntimeErrors();
};

void CanExpressionTest::integerEndiannessAndTypes()
{
    const std::vector<uint8_t> data = {0x34, 0x12, 0xFE, 0xFF, 0x01, 0x02, 0x03, 0x80};

    auto eval = [&](const char *src) -> double {
        auto res = CanExpression::compile(QString::fromLatin1(src));
        if (!res.ok()) {
            QTest::qFail(qPrintable(res.error), __FILE__, __LINE__);
            return std::numeric_limits<double>::quiet_NaN();
        }
        auto val = res.expr->evaluate(data);
        if (!val.has_value()) {
            QTest::qFail("evaluate returned nullopt", __FILE__, __LINE__);
            return std::numeric_limits<double>::quiet_NaN();
        }
        return *val;
    };

    QCOMPARE(eval("u8(0)"), static_cast<double>(0x34));
    QCOMPARE(eval("b[0]"), static_cast<double>(0x34));
    QCOMPARE(eval("d[1]"), static_cast<double>(0x12));
    QCOMPARE(eval("i8(2)"), -2.0);
    QCOMPARE(eval("u16(0)"), static_cast<double>(0x1234));
    QCOMPARE(eval("u16le(0)"), static_cast<double>(0x1234));
    QCOMPARE(eval("u16be(0)"), static_cast<double>(0x3412));
    QCOMPARE(eval("i16(2)"), -2.0);
    QCOMPARE(eval("i16le(2)"), -2.0);
    QCOMPARE(eval("i16be(2)"), static_cast<double>(static_cast<int16_t>(0xFEFF)));
    QCOMPARE(eval("u32le(4)"), static_cast<double>(0x80030201u));
    QCOMPARE(eval("u32be(4)"), static_cast<double>(0x01020380u));
    QCOMPARE(eval("i32le(4)"), static_cast<double>(static_cast<int32_t>(0x80030201u)));
    QCOMPARE(eval("i32be(4)"), static_cast<double>(static_cast<int32_t>(0x01020380u)));
    QCOMPARE(eval("dlc"), 8.0);
    QCOMPARE(eval("len"), 8.0);
}

void CanExpressionTest::floatFieldsAndNanRejection()
{
    const float fval = -12.5f;
    uint8_t fbytes[4];
    std::memcpy(fbytes, &fval, 4);
    const std::vector<uint8_t> leData = {fbytes[0], fbytes[1], fbytes[2], fbytes[3]};
    const std::vector<uint8_t> beData = {fbytes[3], fbytes[2], fbytes[1], fbytes[0]};

    auto rLe = CanExpression::compile(QStringLiteral("f32(0)"));
    QVERIFY(rLe.ok());
    QCOMPARE(rLe.expr->minRequiredBytes(), uint8_t{4});
    QCOMPARE(*rLe.expr->evaluate(leData), -12.5);

    auto rBe = CanExpression::compile(QStringLiteral("f32be(0)"));
    QVERIFY(rBe.ok());
    QCOMPARE(*rBe.expr->evaluate(beData), -12.5);

    // IEEE-754 quiet NaN in little-endian: 0x7FC00000
    const std::vector<uint8_t> nanData = {0x00, 0x00, 0xC0, 0x7F};
    QVERIFY(!rLe.expr->evaluate(nanData).has_value());
}

void CanExpressionTest::bitAndBitfieldExtraction()
{
    // Byte 0 = 0b1010_0101 (0xA5), Byte 1 = 0b1111_0000 (0xF0)
    const std::vector<uint8_t> data = {0xA5, 0xF0};

    auto eval = [&](const char *src) -> double {
        auto res = CanExpression::compile(QString::fromLatin1(src));
        if (!res.ok()) {
            QTest::qFail(qPrintable(res.error), __FILE__, __LINE__);
            return std::numeric_limits<double>::quiet_NaN();
        }
        auto val = res.expr->evaluate(data);
        if (!val.has_value()) {
            QTest::qFail("evaluate returned nullopt", __FILE__, __LINE__);
            return std::numeric_limits<double>::quiet_NaN();
        }
        return *val;
    };

    QCOMPARE(eval("bit(0, 0)"), 1.0);
    QCOMPARE(eval("bit(0, 1)"), 0.0);
    QCOMPARE(eval("bit(0, 7)"), 1.0);
    QCOMPARE(eval("bits(0, 4)"), 5.0);
    QCOMPARE(eval("bits(4, 4)"), 10.0);
    // bits 12..15 are 0b1111 -> signed 4-bit = -1
    QCOMPARE(eval("sbits(12, 4)"), -1.0);
    // bits 0..3 are 0b0101 -> signed 4-bit = +5
    QCOMPARE(eval("sbits(0, 4)"), 5.0);
}

void CanExpressionTest::arithmeticBitwiseAndMathFunctions()
{
    const std::vector<uint8_t> data = {0x10, 0x20, 0x00, 0x00};

    auto eval = [&](const char *src) -> double {
        auto res = CanExpression::compile(QString::fromLatin1(src));
        if (!res.ok()) {
            QTest::qFail(qPrintable(res.error), __FILE__, __LINE__);
            return std::numeric_limits<double>::quiet_NaN();
        }
        auto val = res.expr->evaluate(data);
        if (!val.has_value()) {
            QTest::qFail("evaluate returned nullopt", __FILE__, __LINE__);
            return std::numeric_limits<double>::quiet_NaN();
        }
        return *val;
    };

    QCOMPARE(eval("2 + 3 * 4"), 14.0);
    QCOMPARE(eval("(2 + 3) * 4"), 20.0);
    QCOMPARE(eval("-(b[0] - b[1])"), 16.0);
    QCOMPARE(eval("(b[0] << 8) | b[1]"), static_cast<double>(0x1020));
    QCOMPARE(eval("0xFF & 0b1010"), 10.0);
    QCOMPARE(eval("abs(-42.5)"), 42.5);
    QCOMPARE(eval("min(10, 3)"), 3.0);
    QCOMPARE(eval("max(10, 3)"), 10.0);
    QCOMPARE(eval("clamp(150, -100, 100)"), 100.0);
    QVERIFY(std::fabs(eval("rad2deg(pi)") - 180.0) < 1e-9);
    QVERIFY(std::fabs(eval("deg2rad(180)") - 3.141592653589793) < 1e-9);
}

void CanExpressionTest::robomasterRealFrames()
{
    // DJI M3508 feedback frame: angle=4096 (0x1000 BE), rpm=-500 (0xFE0C BE), current=1200 (0x04B0 BE), temp=38
    BusMessage msg(0x201);
    msg.setLength(8);
    const uint8_t payload[8] = {0x10, 0x00, 0xFE, 0x0C, 0x04, 0xB0, 38, 0x00};
    for (uint8_t i = 0; i < 8; ++i)
        msg.setByte(i, payload[i]);

    auto angleExpr = CanExpression::compile(QStringLiteral("u16be(0) * 360.0 / 8192.0"));
    QVERIFY(angleExpr.ok());
    QCOMPARE(*angleExpr.expr->evaluate(msg), 180.0);

    auto rpmExpr = CanExpression::compile(QStringLiteral("i16be(2)"));
    QVERIFY(rpmExpr.ok());
    QCOMPARE(*rpmExpr.expr->evaluate(msg), -500.0);
}

void CanExpressionTest::compileAndRuntimeErrors()
{
    QVERIFY(!CanExpression::compile(QStringLiteral("")).ok());
    QVERIFY(!CanExpression::compile(QStringLiteral("   ")).ok());
    QVERIFY(!CanExpression::compile(QStringLiteral("u16(")).ok());
    QVERIFY(!CanExpression::compile(QStringLiteral("unknown_fn(0)")).ok());
    QVERIFY(!CanExpression::compile(QStringLiteral("foo")).ok());
    QVERIFY(!CanExpression::compile(QStringLiteral("u16(63)")).ok());   // needs 65 bytes
    QVERIFY(!CanExpression::compile(QStringLiteral("bit(0, 8)")).ok()); // bit index 0..7
    QVERIFY(!CanExpression::compile(QStringLiteral("1 + +")).ok());

    // Runtime short frame
    auto r = CanExpression::compile(QStringLiteral("f32(4)"));
    QVERIFY(r.ok());
    QCOMPARE(r.expr->minRequiredBytes(), uint8_t{8});
    const std::vector<uint8_t> shortData = {1, 2, 3, 4};
    QVERIFY(!r.expr->evaluate(shortData).has_value());

    // Runtime division by zero
    auto divZero = CanExpression::compile(QStringLiteral("10 / b[0]"));
    QVERIFY(divZero.ok());
    const std::vector<uint8_t> zeroData = {0};
    QVERIFY(!divZero.expr->evaluate(zeroData).has_value());
}

QTEST_MAIN(CanExpressionTest)
#include "CanExpressionTest.moc"
