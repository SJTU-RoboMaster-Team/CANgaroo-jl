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

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <QString>

class BusMessage;

/// Immutable compiled single-frame CAN payload expression.
///
/// Compiles a lightweight arithmetic/bitwise/field-extraction expression once
/// into flat bytecode and evaluates it against CAN / CAN-FD payloads (up to 64
/// bytes) with no heap allocations at evaluation time. Safe to share across
/// threads via std::shared_ptr<const CanExpression>.
class CanExpression
{
public:
    enum class Op : uint8_t
    {
        PushConst,
        PushLen,
        ReadU8,
        ReadI8,
        ReadU16LE,
        ReadU16BE,
        ReadI16LE,
        ReadI16BE,
        ReadU32LE,
        ReadU32BE,
        ReadI32LE,
        ReadI32BE,
        ReadF32LE,
        ReadF32BE,
        ReadF64LE,
        ReadF64BE,
        ReadBit,
        ReadBitsU,
        ReadBitsS,
        Neg,
        BitNot,
        Add,
        Sub,
        Mul,
        Div,
        Mod,
        Shl,
        Shr,
        BitAnd,
        BitXor,
        BitOr,
        Abs,
        Min,
        Max,
        Clamp,
        Rad2Deg,
        Deg2Rad
    };

    struct Instruction
    {
        Op op = Op::PushConst;
        uint16_t arg0 = 0; // byte offset or start bit
        uint16_t arg1 = 0; // bit index or bit length
        double constant = 0.0;
    };

    struct CompileResult
    {
        std::shared_ptr<const CanExpression> expr;
        QString error;
        int errorPos = -1;

        [[nodiscard]] bool ok() const noexcept { return expr != nullptr; }
    };

    [[nodiscard]] static CompileResult compile(const QString &source);

    [[nodiscard]] const QString &source() const noexcept { return _source; }
    [[nodiscard]] uint8_t minRequiredBytes() const noexcept { return _minRequiredBytes; }

    [[nodiscard]] std::optional<double> evaluate(std::span<const uint8_t> payload) const noexcept;
    [[nodiscard]] std::optional<double> evaluate(const BusMessage &msg) const noexcept;

private:
    QString _source;
    std::vector<Instruction> _code;
    uint8_t _minRequiredBytes = 0;
};
