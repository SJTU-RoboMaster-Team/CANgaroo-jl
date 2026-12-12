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

#include "CanExpression.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>

#include "BusMessage.h"

namespace {

constexpr int kMaxCanBytes = BusMessage::k_maxDataBytes; // 64
constexpr int kMaxEvalStack = 128;

enum class TokenKind : uint8_t
{
    End,
    Number,
    Ident,
    LParen,
    RParen,
    LBracket,
    RBracket,
    Comma,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    Tilde,
    Amp,
    Pipe,
    Caret,
    Shl,
    Shr,
    Invalid
};

struct Token
{
    TokenKind kind = TokenKind::End;
    QString text;
    double numberValue = 0.0;
    bool isInteger = false;
    int pos = 0;
};

bool isIdentStart(QChar c)
{
    return c.isLetter() || c == QLatin1Char('_');
}

bool isIdentCont(QChar c)
{
    return c.isLetterOrNumber() || c == QLatin1Char('_');
}

Token lexNext(const QString &src, int &i, QString &error, int &errorPos)
{
    const int n = src.size();
    while (i < n && src[i].isSpace())
        ++i;

    if (i >= n)
        return Token{TokenKind::End, {}, 0.0, false, i};

    const int start = i;
    const QChar c = src[i];

    // Numbers: decimal, float, 0x..., 0b...
    if (c.isDigit() || (c == QLatin1Char('.') && i + 1 < n && src[i + 1].isDigit()))
    {
        if (c == QLatin1Char('0') && i + 1 < n &&
            (src[i + 1] == QLatin1Char('x') || src[i + 1] == QLatin1Char('X')))
        {
            i += 2;
            const int digitsStart = i;
            while (i < n && (src[i].isDigit() ||
                             (src[i] >= QLatin1Char('a') && src[i] <= QLatin1Char('f')) ||
                             (src[i] >= QLatin1Char('A') && src[i] <= QLatin1Char('F'))))
                ++i;
            if (i == digitsStart)
            {
                error = QStringLiteral("Invalid hex literal");
                errorPos = start;
                return Token{TokenKind::Invalid, {}, 0.0, false, start};
            }
            bool ok = false;
            const qulonglong v = src.mid(digitsStart, i - digitsStart).toULongLong(&ok, 16);
            if (!ok)
            {
                error = QStringLiteral("Hex literal out of range");
                errorPos = start;
                return Token{TokenKind::Invalid, {}, 0.0, false, start};
            }
            return Token{TokenKind::Number, src.mid(start, i - start), static_cast<double>(v), true, start};
        }
        if (c == QLatin1Char('0') && i + 1 < n &&
            (src[i + 1] == QLatin1Char('b') || src[i + 1] == QLatin1Char('B')))
        {
            i += 2;
            const int digitsStart = i;
            while (i < n && (src[i] == QLatin1Char('0') || src[i] == QLatin1Char('1')))
                ++i;
            if (i == digitsStart)
            {
                error = QStringLiteral("Invalid binary literal");
                errorPos = start;
                return Token{TokenKind::Invalid, {}, 0.0, false, start};
            }
            bool ok = false;
            const qulonglong v = src.mid(digitsStart, i - digitsStart).toULongLong(&ok, 2);
            if (!ok)
            {
                error = QStringLiteral("Binary literal out of range");
                errorPos = start;
                return Token{TokenKind::Invalid, {}, 0.0, false, start};
            }
            return Token{TokenKind::Number, src.mid(start, i - start), static_cast<double>(v), true, start};
        }

        bool hasDotOrExp = false;
        while (i < n && src[i].isDigit())
            ++i;
        if (i < n && src[i] == QLatin1Char('.'))
        {
            hasDotOrExp = true;
            ++i;
            while (i < n && src[i].isDigit())
                ++i;
        }
        if (i < n && (src[i] == QLatin1Char('e') || src[i] == QLatin1Char('E')))
        {
            hasDotOrExp = true;
            ++i;
            if (i < n && (src[i] == QLatin1Char('+') || src[i] == QLatin1Char('-')))
                ++i;
            const int expStart = i;
            while (i < n && src[i].isDigit())
                ++i;
            if (i == expStart)
            {
                error = QStringLiteral("Invalid exponent in number literal");
                errorPos = start;
                return Token{TokenKind::Invalid, {}, 0.0, false, start};
            }
        }
        const QString text = src.mid(start, i - start);
        bool ok = false;
        const double v = text.toDouble(&ok);
        if (!ok || !std::isfinite(v))
        {
            error = QStringLiteral("Invalid numeric literal '%1'").arg(text);
            errorPos = start;
            return Token{TokenKind::Invalid, {}, 0.0, false, start};
        }
        return Token{TokenKind::Number, text, v, !hasDotOrExp, start};
    }

    // Identifier
    if (isIdentStart(c))
    {
        while (i < n && isIdentCont(src[i]))
            ++i;
        return Token{TokenKind::Ident, src.mid(start, i - start), 0.0, false, start};
    }

    // Two-char operators
    if (c == QLatin1Char('<') && i + 1 < n && src[i + 1] == QLatin1Char('<'))
    {
        i += 2;
        return Token{TokenKind::Shl, QStringLiteral("<<"), 0.0, false, start};
    }
    if (c == QLatin1Char('>') && i + 1 < n && src[i + 1] == QLatin1Char('>'))
    {
        i += 2;
        return Token{TokenKind::Shr, QStringLiteral(">>"), 0.0, false, start};
    }

    ++i;
    switch (c.unicode())
    {
    case '(': return Token{TokenKind::LParen, QStringLiteral("("), 0.0, false, start};
    case ')': return Token{TokenKind::RParen, QStringLiteral(")"), 0.0, false, start};
    case '[': return Token{TokenKind::LBracket, QStringLiteral("["), 0.0, false, start};
    case ']': return Token{TokenKind::RBracket, QStringLiteral("]"), 0.0, false, start};
    case ',': return Token{TokenKind::Comma, QStringLiteral(","), 0.0, false, start};
    case '+': return Token{TokenKind::Plus, QStringLiteral("+"), 0.0, false, start};
    case '-': return Token{TokenKind::Minus, QStringLiteral("-"), 0.0, false, start};
    case '*': return Token{TokenKind::Star, QStringLiteral("*"), 0.0, false, start};
    case '/': return Token{TokenKind::Slash, QStringLiteral("/"), 0.0, false, start};
    case '%': return Token{TokenKind::Percent, QStringLiteral("%"), 0.0, false, start};
    case '~': return Token{TokenKind::Tilde, QStringLiteral("~"), 0.0, false, start};
    case '&': return Token{TokenKind::Amp, QStringLiteral("&"), 0.0, false, start};
    case '|': return Token{TokenKind::Pipe, QStringLiteral("|"), 0.0, false, start};
    case '^': return Token{TokenKind::Caret, QStringLiteral("^"), 0.0, false, start};
    default:
        error = QStringLiteral("Unexpected character '%1'").arg(c);
        errorPos = start;
        return Token{TokenKind::Invalid, {}, 0.0, false, start};
    }
}

class Parser
{
public:
    explicit Parser(const QString &src) : _src(src)
    {
        advance();
    }

    bool parse(std::vector<CanExpression::Instruction> &code, uint8_t &minBytes, QString &error, int &errorPos)
    {
        if (!_error.isEmpty())
        {
            error = _error;
            errorPos = _errorPos;
            return false;
        }
        if (_cur.kind == TokenKind::End)
        {
            error = QStringLiteral("Expression is empty");
            errorPos = 0;
            return false;
        }
        if (!parseBitOr())
        {
            error = _error;
            errorPos = _errorPos;
            return false;
        }
        if (_cur.kind != TokenKind::End)
        {
            fail(QStringLiteral("Unexpected token '%1'").arg(_cur.text), _cur.pos);
            error = _error;
            errorPos = _errorPos;
            return false;
        }
        code = std::move(_code);
        minBytes = _minBytes;
        return true;
    }

private:
    void advance()
    {
        if (!_error.isEmpty())
            return;
        _cur = lexNext(_src, _pos, _error, _errorPos);
    }

    bool fail(const QString &msg, int pos)
    {
        if (_error.isEmpty())
        {
            _error = msg;
            _errorPos = pos;
        }
        return false;
    }

    bool expect(TokenKind kind, const char *what)
    {
        if (_cur.kind != kind)
            return fail(QStringLiteral("Expected %1").arg(QLatin1String(what)), _cur.pos);
        advance();
        return _error.isEmpty();
    }

    void noteRequiredBytes(int endByteExclusive)
    {
        if (endByteExclusive > static_cast<int>(_minBytes))
            _minBytes = static_cast<uint8_t>(endByteExclusive);
    }

    bool parseBitOr()
    {
        if (!parseBitXor()) return false;
        while (_cur.kind == TokenKind::Pipe)
        {
            advance();
            if (!parseBitXor()) return false;
            _code.push_back({CanExpression::Op::BitOr});
        }
        return _error.isEmpty();
    }

    bool parseBitXor()
    {
        if (!parseBitAnd()) return false;
        while (_cur.kind == TokenKind::Caret)
        {
            advance();
            if (!parseBitAnd()) return false;
            _code.push_back({CanExpression::Op::BitXor});
        }
        return _error.isEmpty();
    }

    bool parseBitAnd()
    {
        if (!parseShift()) return false;
        while (_cur.kind == TokenKind::Amp)
        {
            advance();
            if (!parseShift()) return false;
            _code.push_back({CanExpression::Op::BitAnd});
        }
        return _error.isEmpty();
    }

    bool parseShift()
    {
        if (!parseAddSub()) return false;
        while (_cur.kind == TokenKind::Shl || _cur.kind == TokenKind::Shr)
        {
            const auto op = (_cur.kind == TokenKind::Shl) ? CanExpression::Op::Shl : CanExpression::Op::Shr;
            advance();
            if (!parseAddSub()) return false;
            _code.push_back({op});
        }
        return _error.isEmpty();
    }

    bool parseAddSub()
    {
        if (!parseMulDiv()) return false;
        while (_cur.kind == TokenKind::Plus || _cur.kind == TokenKind::Minus)
        {
            const auto op = (_cur.kind == TokenKind::Plus) ? CanExpression::Op::Add : CanExpression::Op::Sub;
            advance();
            if (!parseMulDiv()) return false;
            _code.push_back({op});
        }
        return _error.isEmpty();
    }

    bool parseMulDiv()
    {
        if (!parseUnary()) return false;
        while (_cur.kind == TokenKind::Star || _cur.kind == TokenKind::Slash || _cur.kind == TokenKind::Percent)
        {
            const auto op = (_cur.kind == TokenKind::Star)
                                ? CanExpression::Op::Mul
                                : ((_cur.kind == TokenKind::Slash) ? CanExpression::Op::Div : CanExpression::Op::Mod);
            advance();
            if (!parseUnary()) return false;
            _code.push_back({op});
        }
        return _error.isEmpty();
    }

    bool parseUnary()
    {
        if (_cur.kind == TokenKind::Plus)
        {
            advance();
            return parseUnary();
        }
        if (_cur.kind == TokenKind::Minus)
        {
            advance();
            if (!parseUnary()) return false;
            _code.push_back({CanExpression::Op::Neg});
            return true;
        }
        if (_cur.kind == TokenKind::Tilde)
        {
            advance();
            if (!parseUnary()) return false;
            _code.push_back({CanExpression::Op::BitNot});
            return true;
        }
        return parsePrimary();
    }

    bool parseConstInt(int &out, int minVal, int maxVal, const char *label)
    {
        if (_cur.kind != TokenKind::Number || !_cur.isInteger)
            return fail(QStringLiteral("Expected integer %1").arg(QLatin1String(label)), _cur.pos);
        const int pos = _cur.pos;
        const double v = _cur.numberValue;
        if (v < minVal || v > maxVal)
            return fail(QStringLiteral("%1 out of range (%2..%3)").arg(QLatin1String(label)).arg(minVal).arg(maxVal), pos);
        out = static_cast<int>(v);
        advance();
        return _error.isEmpty();
    }

    bool parsePrimary()
    {
        if (_cur.kind == TokenKind::Number)
        {
            _code.push_back({CanExpression::Op::PushConst, 0, 0, _cur.numberValue});
            advance();
            return _error.isEmpty();
        }
        if (_cur.kind == TokenKind::LParen)
        {
            advance();
            if (!parseBitOr()) return false;
            return expect(TokenKind::RParen, "')'");
        }
        if (_cur.kind == TokenKind::Ident)
        {
            const QString name = _cur.text.toLower();
            const int namePos = _cur.pos;
            advance();

            // Subscript: b[off] / d[off]
            if (_cur.kind == TokenKind::LBracket)
            {
                if (name != QLatin1String("b") && name != QLatin1String("d"))
                    return fail(QStringLiteral("Only b[i] or d[i] supports indexing"), namePos);
                advance();
                int off = 0;
                if (!parseConstInt(off, 0, kMaxCanBytes - 1, "byte offset"))
                    return false;
                if (!expect(TokenKind::RBracket, "']'"))
                    return false;
                noteRequiredBytes(off + 1);
                _code.push_back({CanExpression::Op::ReadU8, static_cast<uint16_t>(off)});
                return true;
            }

            // Function call
            if (_cur.kind == TokenKind::LParen)
                return parseCall(name, namePos);

            // Built-in constants/properties
            if (name == QLatin1String("dlc") || name == QLatin1String("len"))
            {
                _code.push_back({CanExpression::Op::PushLen});
                return true;
            }
            if (name == QLatin1String("pi"))
            {
                _code.push_back({CanExpression::Op::PushConst, 0, 0, std::numbers::pi});
                return true;
            }
            return fail(QStringLiteral("Unknown identifier '%1'").arg(name), namePos);
        }
        return fail(QStringLiteral("Expected value or expression"), _cur.pos);
    }

    bool parseTypedField(CanExpression::Op op, int widthBytes)
    {
        int off = 0;
        if (!parseConstInt(off, 0, kMaxCanBytes - widthBytes, "byte offset"))
            return false;
        if (!expect(TokenKind::RParen, "')'"))
            return false;
        noteRequiredBytes(off + widthBytes);
        _code.push_back({op, static_cast<uint16_t>(off)});
        return true;
    }

    bool parseMathArgs(int expectedCount, CanExpression::Op op)
    {
        for (int k = 0; k < expectedCount; ++k)
        {
            if (k > 0 && !expect(TokenKind::Comma, "','"))
                return false;
            if (!parseBitOr())
                return false;
        }
        if (!expect(TokenKind::RParen, "')'"))
            return false;
        _code.push_back({op});
        return true;
    }

    bool parseCall(const QString &name, int namePos)
    {
        advance(); // consume '('

        // Typed byte readers (bare names default to little-endian)
        if (name == QLatin1String("u8"))    return parseTypedField(CanExpression::Op::ReadU8, 1);
        if (name == QLatin1String("i8"))    return parseTypedField(CanExpression::Op::ReadI8, 1);
        if (name == QLatin1String("u16") || name == QLatin1String("u16le")) return parseTypedField(CanExpression::Op::ReadU16LE, 2);
        if (name == QLatin1String("u16be")) return parseTypedField(CanExpression::Op::ReadU16BE, 2);
        if (name == QLatin1String("i16") || name == QLatin1String("i16le")) return parseTypedField(CanExpression::Op::ReadI16LE, 2);
        if (name == QLatin1String("i16be")) return parseTypedField(CanExpression::Op::ReadI16BE, 2);
        if (name == QLatin1String("u32") || name == QLatin1String("u32le")) return parseTypedField(CanExpression::Op::ReadU32LE, 4);
        if (name == QLatin1String("u32be")) return parseTypedField(CanExpression::Op::ReadU32BE, 4);
        if (name == QLatin1String("i32") || name == QLatin1String("i32le")) return parseTypedField(CanExpression::Op::ReadI32LE, 4);
        if (name == QLatin1String("i32be")) return parseTypedField(CanExpression::Op::ReadI32BE, 4);
        if (name == QLatin1String("f32") || name == QLatin1String("f32le")) return parseTypedField(CanExpression::Op::ReadF32LE, 4);
        if (name == QLatin1String("f32be")) return parseTypedField(CanExpression::Op::ReadF32BE, 4);
        if (name == QLatin1String("f64") || name == QLatin1String("f64le")) return parseTypedField(CanExpression::Op::ReadF64LE, 8);
        if (name == QLatin1String("f64be")) return parseTypedField(CanExpression::Op::ReadF64BE, 8);

        if (name == QLatin1String("bit"))
        {
            int byteOff = 0, bitIdx = 0;
            if (!parseConstInt(byteOff, 0, kMaxCanBytes - 1, "byte offset")) return false;
            if (!expect(TokenKind::Comma, "','")) return false;
            if (!parseConstInt(bitIdx, 0, 7, "bit index")) return false;
            if (!expect(TokenKind::RParen, "')'")) return false;
            noteRequiredBytes(byteOff + 1);
            _code.push_back({CanExpression::Op::ReadBit, static_cast<uint16_t>(byteOff), static_cast<uint16_t>(bitIdx)});
            return true;
        }
        if (name == QLatin1String("bits") || name == QLatin1String("sbits"))
        {
            int startBit = 0, bitLen = 0;
            if (!parseConstInt(startBit, 0, kMaxCanBytes * 8 - 1, "start bit")) return false;
            if (!expect(TokenKind::Comma, "','")) return false;
            if (!parseConstInt(bitLen, 1, 53, "bit length")) return false;
            if (startBit + bitLen > kMaxCanBytes * 8)
                return fail(QStringLiteral("Bitfield exceeds 64-byte CAN-FD limit"), namePos);
            if (!expect(TokenKind::RParen, "')'")) return false;
            noteRequiredBytes((startBit + bitLen + 7) / 8);
            const auto op = (name == QLatin1String("sbits")) ? CanExpression::Op::ReadBitsS : CanExpression::Op::ReadBitsU;
            _code.push_back({op, static_cast<uint16_t>(startBit), static_cast<uint16_t>(bitLen)});
            return true;
        }

        // Math functions
        if (name == QLatin1String("abs"))     return parseMathArgs(1, CanExpression::Op::Abs);
        if (name == QLatin1String("min"))     return parseMathArgs(2, CanExpression::Op::Min);
        if (name == QLatin1String("max"))     return parseMathArgs(2, CanExpression::Op::Max);
        if (name == QLatin1String("clamp"))   return parseMathArgs(3, CanExpression::Op::Clamp);
        if (name == QLatin1String("rad2deg")) return parseMathArgs(1, CanExpression::Op::Rad2Deg);
        if (name == QLatin1String("deg2rad")) return parseMathArgs(1, CanExpression::Op::Deg2Rad);

        return fail(QStringLiteral("Unknown function '%1'").arg(name), namePos);
    }

    const QString &_src;
    int _pos = 0;
    Token _cur;
    std::vector<CanExpression::Instruction> _code;
    uint8_t _minBytes = 0;
    QString _error;
    int _errorPos = -1;
};

uint16_t readU16LE(const uint8_t *p) noexcept
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint16_t readU16BE(const uint8_t *p) noexcept
{
    return (static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]);
}

uint32_t readU32LE(const uint8_t *p) noexcept
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint32_t readU32BE(const uint8_t *p) noexcept
{
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

uint64_t readU64LE(const uint8_t *p) noexcept
{
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i)
        v |= static_cast<uint64_t>(p[i]) << (i * 8);
    return v;
}

uint64_t readU64BE(const uint8_t *p) noexcept
{
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i)
        v = (v << 8) | static_cast<uint64_t>(p[i]);
    return v;
}

uint64_t readBitsLE(const uint8_t *p, uint16_t startBit, uint16_t bitLen) noexcept
{
    uint64_t acc = 0;
    for (uint16_t i = 0; i < bitLen; ++i)
    {
        const uint16_t bitPos = static_cast<uint16_t>(startBit + i);
        const uint8_t bitVal = (p[bitPos / 8] >> (bitPos % 8)) & 1u;
        acc |= static_cast<uint64_t>(bitVal) << i;
    }
    return acc;
}

} // namespace

CanExpression::CompileResult CanExpression::compile(const QString &source)
{
    CompileResult result;
    const QString trimmed = source.trimmed();
    Parser parser(trimmed);

    std::vector<Instruction> code;
    uint8_t minBytes = 0;
    if (!parser.parse(code, minBytes, result.error, result.errorPos))
        return result;

    auto expr = std::make_shared<CanExpression>();
    expr->_source = trimmed;
    expr->_code = std::move(code);
    expr->_minRequiredBytes = minBytes;
    result.expr = std::move(expr);
    return result;
}

std::optional<double> CanExpression::evaluate(std::span<const uint8_t> payload) const noexcept
{
    if (payload.size() < _minRequiredBytes)
        return std::nullopt;

    std::array<double, kMaxEvalStack> stack{};
    int sp = 0;
    const uint8_t *p = payload.data();

    auto push = [&](double v) noexcept -> bool {
        if (sp >= kMaxEvalStack)
            return false;
        stack[sp++] = v;
        return true;
    };

    for (const Instruction &ins : _code)
    {
        switch (ins.op)
        {
        case Op::PushConst:
            if (!push(ins.constant)) return std::nullopt;
            break;
        case Op::PushLen:
            if (!push(static_cast<double>(payload.size()))) return std::nullopt;
            break;
        case Op::ReadU8:
            if (!push(static_cast<double>(p[ins.arg0]))) return std::nullopt;
            break;
        case Op::ReadI8:
            if (!push(static_cast<double>(static_cast<int8_t>(p[ins.arg0])))) return std::nullopt;
            break;
        case Op::ReadU16LE:
            if (!push(static_cast<double>(readU16LE(p + ins.arg0)))) return std::nullopt;
            break;
        case Op::ReadU16BE:
            if (!push(static_cast<double>(readU16BE(p + ins.arg0)))) return std::nullopt;
            break;
        case Op::ReadI16LE:
            if (!push(static_cast<double>(static_cast<int16_t>(readU16LE(p + ins.arg0))))) return std::nullopt;
            break;
        case Op::ReadI16BE:
            if (!push(static_cast<double>(static_cast<int16_t>(readU16BE(p + ins.arg0))))) return std::nullopt;
            break;
        case Op::ReadU32LE:
            if (!push(static_cast<double>(readU32LE(p + ins.arg0)))) return std::nullopt;
            break;
        case Op::ReadU32BE:
            if (!push(static_cast<double>(readU32BE(p + ins.arg0)))) return std::nullopt;
            break;
        case Op::ReadI32LE:
            if (!push(static_cast<double>(static_cast<int32_t>(readU32LE(p + ins.arg0))))) return std::nullopt;
            break;
        case Op::ReadI32BE:
            if (!push(static_cast<double>(static_cast<int32_t>(readU32BE(p + ins.arg0))))) return std::nullopt;
            break;
        case Op::ReadF32LE:
        case Op::ReadF32BE:
        {
            const uint32_t bits = (ins.op == Op::ReadF32LE) ? readU32LE(p + ins.arg0) : readU32BE(p + ins.arg0);
            float f = 0.0f;
            std::memcpy(&f, &bits, sizeof(float));
            if (!push(static_cast<double>(f))) return std::nullopt;
            break;
        }
        case Op::ReadF64LE:
        case Op::ReadF64BE:
        {
            const uint64_t bits = (ins.op == Op::ReadF64LE) ? readU64LE(p + ins.arg0) : readU64BE(p + ins.arg0);
            double d = 0.0;
            std::memcpy(&d, &bits, sizeof(double));
            if (!push(d)) return std::nullopt;
            break;
        }
        case Op::ReadBit:
            if (!push(static_cast<double>((p[ins.arg0] >> ins.arg1) & 1u))) return std::nullopt;
            break;
        case Op::ReadBitsU:
            if (!push(static_cast<double>(readBitsLE(p, ins.arg0, ins.arg1)))) return std::nullopt;
            break;
        case Op::ReadBitsS:
        {
            uint64_t raw = readBitsLE(p, ins.arg0, ins.arg1);
            const uint64_t signBit = uint64_t{1} << (ins.arg1 - 1);
            int64_t signedVal = (raw & signBit) ? static_cast<int64_t>(raw | (~uint64_t{0} << ins.arg1))
                                                : static_cast<int64_t>(raw);
            if (!push(static_cast<double>(signedVal))) return std::nullopt;
            break;
        }
        case Op::Neg:
            if (sp < 1) return std::nullopt;
            stack[sp - 1] = -stack[sp - 1];
            break;
        case Op::BitNot:
            if (sp < 1) return std::nullopt;
            stack[sp - 1] = static_cast<double>(~static_cast<int64_t>(stack[sp - 1]));
            break;
        case Op::Add:
            if (sp < 2) return std::nullopt;
            stack[sp - 2] += stack[sp - 1];
            --sp;
            break;
        case Op::Sub:
            if (sp < 2) return std::nullopt;
            stack[sp - 2] -= stack[sp - 1];
            --sp;
            break;
        case Op::Mul:
            if (sp < 2) return std::nullopt;
            stack[sp - 2] *= stack[sp - 1];
            --sp;
            break;
        case Op::Div:
            if (sp < 2 || stack[sp - 1] == 0.0) return std::nullopt;
            stack[sp - 2] /= stack[sp - 1];
            --sp;
            break;
        case Op::Mod:
            if (sp < 2 || stack[sp - 1] == 0.0) return std::nullopt;
            stack[sp - 2] = std::fmod(stack[sp - 2], stack[sp - 1]);
            --sp;
            break;
        case Op::Shl:
        {
            if (sp < 2) return std::nullopt;
            const int64_t shift = static_cast<int64_t>(stack[sp - 1]);
            if (shift < 0 || shift >= 64) return std::nullopt;
            const uint64_t lhs = static_cast<uint64_t>(static_cast<int64_t>(stack[sp - 2]));
            stack[sp - 2] = static_cast<double>(static_cast<int64_t>(lhs << shift));
            --sp;
            break;
        }
        case Op::Shr:
        {
            if (sp < 2) return std::nullopt;
            const int64_t shift = static_cast<int64_t>(stack[sp - 1]);
            if (shift < 0 || shift >= 64) return std::nullopt;
            stack[sp - 2] = static_cast<double>(static_cast<int64_t>(stack[sp - 2]) >> shift);
            --sp;
            break;
        }
        case Op::BitAnd:
            if (sp < 2) return std::nullopt;
            stack[sp - 2] = static_cast<double>(static_cast<int64_t>(stack[sp - 2]) & static_cast<int64_t>(stack[sp - 1]));
            --sp;
            break;
        case Op::BitXor:
            if (sp < 2) return std::nullopt;
            stack[sp - 2] = static_cast<double>(static_cast<int64_t>(stack[sp - 2]) ^ static_cast<int64_t>(stack[sp - 1]));
            --sp;
            break;
        case Op::BitOr:
            if (sp < 2) return std::nullopt;
            stack[sp - 2] = static_cast<double>(static_cast<int64_t>(stack[sp - 2]) | static_cast<int64_t>(stack[sp - 1]));
            --sp;
            break;
        case Op::Abs:
            if (sp < 1) return std::nullopt;
            stack[sp - 1] = std::fabs(stack[sp - 1]);
            break;
        case Op::Min:
            if (sp < 2) return std::nullopt;
            stack[sp - 2] = std::min(stack[sp - 2], stack[sp - 1]);
            --sp;
            break;
        case Op::Max:
            if (sp < 2) return std::nullopt;
            stack[sp - 2] = std::max(stack[sp - 2], stack[sp - 1]);
            --sp;
            break;
        case Op::Clamp:
            if (sp < 3) return std::nullopt;
            stack[sp - 3] = std::clamp(stack[sp - 3], stack[sp - 2], stack[sp - 1]);
            sp -= 2;
            break;
        case Op::Rad2Deg:
            if (sp < 1) return std::nullopt;
            stack[sp - 1] *= (180.0 / std::numbers::pi);
            break;
        case Op::Deg2Rad:
            if (sp < 1) return std::nullopt;
            stack[sp - 1] *= (std::numbers::pi / 180.0);
            break;
        }
    }

    if (sp != 1 || !std::isfinite(stack[0]))
        return std::nullopt;
    return stack[0];
}

std::optional<double> CanExpression::evaluate(const BusMessage &msg) const noexcept
{
    const uint8_t len = msg.getLength();
    return evaluate(std::span<const uint8_t>(msg.getData(), len));
}
