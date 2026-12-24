/*

  Copyright (c) 2015, 2016 Hubert Denkmair <hubert@denkmair.de>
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

#include "BusListener.h"
#include "BusInterface.h"

#include <QThread>

#include "core/Backend.h"
#include "core/BusMessage.h"
#include "core/BusTrace.h"

BusListener::BusListener(QObject *parent, Backend &backend, BusInterface &intf)
  : QObject(parent),
    _backend(backend),
    _intf(intf),
    _shouldBeRunning(true),
    _openComplete(false)
{
    _thread = new QThread();
}

BusListener::~BusListener()
{
    delete _thread;
}

BusInterfaceId BusListener::getInterfaceId()
{
    return _intf.getId();
}

BusInterface &BusListener::getInterface()
{
    return _intf;
}

void BusListener::run()
{
    // Note: open and close done from run() so all operations take place in the same thread
    //BusMessage msg;
    QList<BusMessage> rxMessages;
    BusTrace *trace = _backend.getTrace();

    _intf.open();

    qRegisterMetaType<log_level_t >("log_level_t");
    log_info(QString(tr("Interface #%1: %2, Version: %3")).arg(QString::number(_intf.getId()), _intf.getName(), _intf.getVersion()));

    _openComplete = true;
    while (_shouldBeRunning) {
        const bool hasMessages = _intf.readMessage(rxMessages, 100);
        const bool gotFrames = !rxMessages.isEmpty();

        if (hasMessages) {
            for(const BusMessage &msg: std::as_const(rxMessages))
            {
                // Bit accounting for the bus-load display happens here: drivers
                // only deliver frames, they no longer count bits themselves.
                _intf.addFrameBits(msg);
                trace->enqueueMessage(msg, false);
            }
            rxMessages.clear();
        }
        else if(_intf.isOpen() == false)
        {
            const QString ifName = _intf.getName();
            const BusInterfaceId ifId = _intf.getId();
            const QString reason = tr("Device connection lost or closed unexpectedly");
            log_error(QString(tr("Error on interface %1; channel closed.")).arg(ifName));
            rxMessages.clear();
            if (_shouldBeRunning)
            {
                emit interfaceDisconnected(ifId, ifName, reason);
            }
            break;

        }
        else
        {
            rxMessages.clear();
        }

        // A driver that blocks in readMessage() already paces this loop. Sleeping
        // here as well would cap reception to roughly one frame per timer tick:
        // at 1 kHz the bus then outruns the listener and the trace falls behind.
        // Only yield when the read returned nothing, so a non-blocking driver
        // cannot busy-spin.
        if (!gotFrames) {
            QThread::msleep(1);
        }
    }
    _intf.close();
    _thread->quit();
}

void BusListener::startThread()
{
    moveToThread(_thread);
    connect(_thread, &QThread::started, this, &BusListener::run);
    _thread->start();

    // Wait for interface to be open before returning so that beginMeasurement is emitted after interface open
    while(!_openComplete)
      QThread::usleep(250);
}

void BusListener::requestStop()
{
    _shouldBeRunning = false;
}

void BusListener::waitFinish()
{
    requestStop();
    _thread->wait();
}
