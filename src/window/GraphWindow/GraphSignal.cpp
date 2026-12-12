/*

  Copyright (c) 2026 Patrick Felixberger

  This file is part of CANgaroo.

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

#include "GraphSignal.h"
#include "db/model/CanDbSignal.h"
#include "db/model/CanDbMessage.h"

#include <cmath>
#include <span>
#include <QtGlobal>

GraphSignal::GraphSignal(CanDbSignal *signal)
    : _data(CanData{signal})
{
    Q_ASSERT(signal != nullptr);
}

GraphSignal::GraphSignal(uint16_t interfaceId, unsigned bitrate, const QString &label)
    : _data(BusLoadData{interfaceId, bitrate, label})
{
}

GraphSignal::GraphSignal(uint32_t canId, bool isExtended, const QString &label,
                         const QString &unit, std::shared_ptr<const CanExpression> expr)
    : _data(ExprData{canId, isExtended, label, unit, std::move(expr)})
{
    Q_ASSERT(std::get<ExprData>(_data).expr != nullptr);
}

QString GraphSignal::name() const
{
    if (isBusLoad())
        return std::get<BusLoadData>(_data).label;
    if (isExpression())
    {
        const auto &e = std::get<ExprData>(_data);
        if (!e.label.isEmpty())
            return e.label;
        const int hexWidth = e.isExtended ? 8 : 3;
        const QString idHex = QString::number(e.canId, 16).toUpper().rightJustified(hexWidth, QLatin1Char('0'));
        return QStringLiteral("0x%1: %2").arg(idHex, e.expr ? e.expr->source() : QString());
    }
    return std::get<CanData>(_data).signal->name();
}

QString GraphSignal::unit() const
{
    if (isBusLoad())
        return QStringLiteral("%");
    if (isExpression())
        return std::get<ExprData>(_data).unit;
    return std::get<CanData>(_data).signal->getUnit();
}

double GraphSignal::minValue() const
{
    if (isBusLoad())
        return 0.0;
    if (isExpression())
        return 0.0;
    return std::get<CanData>(_data).signal->getMinimumValue();
}

double GraphSignal::maxValue() const
{
    if (isBusLoad())
        return 100.0;
    if (isExpression())
        return 0.0;
    return std::get<CanData>(_data).signal->getMaximumValue();
}

QString GraphSignal::parentName() const
{
    if (isBusLoad())
        return QStringLiteral("Bus Load");
    if (isExpression())
    {
        const auto &e = std::get<ExprData>(_data);
        const int hexWidth = e.isExtended ? 8 : 3;
        const QString idHex = QString::number(e.canId, 16).toUpper().rightJustified(hexWidth, QLatin1Char('0'));
        return QStringLiteral("0x%1").arg(idHex);
    }
    auto *msg = std::get<CanData>(_data).signal->getParentMessage();
    return msg ? msg->getName() : QString();
}

QString GraphSignal::comment() const
{
    if (isBusLoad())
        return {};
    if (isExpression())
        return expressionSource();
    return std::get<CanData>(_data).signal->comment();
}

bool GraphSignal::isBusLoad() const noexcept
{
    return std::holds_alternative<BusLoadData>(_data);
}

bool GraphSignal::isExpression() const noexcept
{
    return std::holds_alternative<ExprData>(_data);
}

uint16_t GraphSignal::busLoadInterfaceId() const noexcept
{
    if (!isBusLoad()) return 0xFFFF;
    return std::get<BusLoadData>(_data).interfaceId;
}

unsigned GraphSignal::busLoadBitrate() const noexcept
{
    if (!isBusLoad()) return 0;
    return std::get<BusLoadData>(_data).bitrate;
}

uint32_t GraphSignal::expressionCanId() const noexcept
{
    if (!isExpression()) return 0;
    return std::get<ExprData>(_data).canId;
}

bool GraphSignal::expressionIsExtended() const noexcept
{
    if (!isExpression()) return false;
    return std::get<ExprData>(_data).isExtended;
}

QString GraphSignal::expressionSource() const
{
    if (!isExpression()) return {};
    const auto &e = std::get<ExprData>(_data);
    return e.expr ? e.expr->source() : QString();
}

std::shared_ptr<const CanExpression> GraphSignal::expression() const
{
    if (!isExpression()) return {};
    return std::get<ExprData>(_data).expr;
}

bool GraphSignal::isPresentInMessage(const BusMessage &msg) const
{
    if (isBusLoad())
        return false; // handled separately in the decoder worker
    if (isExpression())
    {
        const auto &e = std::get<ExprData>(_data);
        if (!e.expr || msg.isRTR() || msg.isErrorFrame())
            return false;
        if (msg.getRawId() != e.canId || msg.isExtended() != e.isExtended)
            return false;
        return msg.getLength() >= e.expr->minRequiredBytes();
    }
    return std::get<CanData>(_data).signal->isPresentInMessage(msg);
}

double GraphSignal::extractPhysicalFromMessage(const BusMessage &msg) const
{
    if (const auto val = tryExtractPhysicalFromMessage(msg))
        return *val;
    return 0.0;
}

std::optional<double> GraphSignal::tryExtractPhysicalFromMessage(const BusMessage &msg) const
{
    if (isBusLoad())
        return std::nullopt;
    if (isExpression())
    {
        const auto &e = std::get<ExprData>(_data);
        if (!e.expr)
            return std::nullopt;
        return e.expr->evaluate(msg);
    }
    const double val = std::get<CanData>(_data).signal->extractPhysicalFromMessage(msg);
    if (!std::isfinite(val))
        return std::nullopt;
    return val;
}

CanDbSignal *GraphSignal::asCanSignal() const noexcept
{
    if (!std::holds_alternative<CanData>(_data)) return nullptr;
    return std::get<CanData>(_data).signal;
}

