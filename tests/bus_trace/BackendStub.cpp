/*

  Copyright (c) 2026 Schildkroet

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

// Minimal Backend / MeasurementSetup stubs for pure QtCore BusTrace tests.

#include "core/Backend.h"
#include "core/MeasurementSetup.h"
#include "core/MotorManager.h"
#include "core/TraceRecorder.h"
#include "core/TriggerCaptureManager.h"

Backend *Backend::_instance = nullptr;

Backend::Backend()
    : QObject(nullptr),
      _measurementRunning(false),
      _measurementStartTime(0),
      _setup(this),
      _trace(nullptr),
      _logModel(nullptr)
{
}

Backend::~Backend() = default;

MeasurementSetup &Backend::getSetup()
{
    return _setup;
}

QString Backend::getInterfaceName(BusInterfaceId)
{
    return QStringLiteral("can0");
}

void Backend::onListenerDisconnected(BusInterfaceId, const QString &, const QString &) {}
void Backend::onMotorConfigChanged() {}

MeasurementSetup::MeasurementSetup(QObject *parent)
    : QObject(parent)
{
}

MeasurementSetup::~MeasurementSetup() = default;

CanDbMessage *MeasurementSetup::findDbMessage(const BusMessage &) const
{
    return nullptr;
}

void TraceRecorder::enqueue(const BusMessage &) {}
void TriggerCaptureManager::enqueue(const BusMessage &) {}
void MotorManager::enqueue(const BusMessage &) {}
