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

#pragma once

#include <memory>
#include <optional>
#include <variant>
#include <QString>
#include "core/BusMessage.h"
#include "core/CanExpression.h"

class CanDbSignal;

// Unified signal reference for graphing — wraps a CAN DBC signal, a virtual
// bus-load signal, or a user-defined single-frame CAN expression.
class GraphSignal
{
public:
    explicit GraphSignal(CanDbSignal *signal);
    GraphSignal(uint16_t interfaceId, unsigned bitrate, const QString &label);
    GraphSignal(uint32_t canId, bool isExtended, const QString &label,
                const QString &unit, std::shared_ptr<const CanExpression> expr);

    QString name() const;
    QString unit() const;
    double minValue() const;
    double maxValue() const;
    QString parentName() const;
    QString comment() const;
    bool isBusLoad() const noexcept;
    bool isExpression() const noexcept;

    uint16_t busLoadInterfaceId() const noexcept;
    unsigned busLoadBitrate() const noexcept;

    uint32_t expressionCanId() const noexcept;
    bool expressionIsExtended() const noexcept;
    QString expressionSource() const;
    std::shared_ptr<const CanExpression> expression() const;

    bool isPresentInMessage(const BusMessage &msg) const;
    double extractPhysicalFromMessage(const BusMessage &msg) const;
    std::optional<double> tryExtractPhysicalFromMessage(const BusMessage &msg) const;

    CanDbSignal *asCanSignal() const noexcept;

private:
    struct CanData     { CanDbSignal *signal; };
    struct BusLoadData { uint16_t interfaceId; unsigned bitrate; QString label; };
    struct ExprData
    {
        uint32_t canId = 0;
        bool isExtended = false;
        QString label;
        QString unit;
        std::shared_ptr<const CanExpression> expr;
    };
    std::variant<CanData, BusLoadData, ExprData> _data;
};
