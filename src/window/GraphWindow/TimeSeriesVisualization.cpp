/*

  Copyright (c) 2026 Jayachandran Dharuman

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

#include "TimeSeriesVisualization.h"
#include <QVBoxLayout>
#include <float.h>
#include <QToolTip>
#include <QMouseEvent>
#include <QEvent>
#include <QGraphicsLineItem>
#include <QGraphicsEllipseItem>
#include <QGraphicsRectItem>
#include <QGraphicsTextItem>
#include <QGraphicsDropShadowEffect>
#include <QPen>
#include <QBrush>
#include <QDateTime>
#include <QTimer>
#include <QtCharts/QValueAxis>
#include <QtCharts/QLineSeries>
#include <QtCharts/QChartView>
#include "core/ThemeManager.h"

TimeSeriesVisualization::TimeSeriesVisualization(QWidget *parent, Backend &backend)
    : VisualizationWidget(parent, backend), _windowDuration(0), _autoScroll(true), _isUpdatingRange(false)
{
    _updateTimer = new QTimer(this);
    connect(_updateTimer, &QTimer::timeout, this, &TimeSeriesVisualization::onActivated);
    _updateTimer->start(30);
    _chart = new QChart();
    _chart->legend()->setVisible(true);
    _chart->legend()->setAlignment(Qt::AlignBottom);
    _chart->setTitle(tr("Time Series Graph"));

    _chartView = new QChartView(_chart);
    _chartView->setRenderHint(QPainter::Antialiasing);
    _chartView->setRubberBand(QChartView::HorizontalRubberBand);
    _chartView->setMouseTracking(true);
    _chartView->viewport()->setMouseTracking(true); // Ensure viewport tracks mouse
    _chartView->viewport()->installEventFilter(this); // Catch events on viewport
    _chartView->installEventFilter(this);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->addWidget(_chartView);
    layout->setContentsMargins(0, 0, 0, 0);

    QValueAxis *axisX = new QValueAxis();
    axisX->setTitleText(tr("Time [s]"));
    _chart->addAxis(axisX, Qt::AlignBottom);
    connect(axisX, &QValueAxis::rangeChanged, this, &TimeSeriesVisualization::onAxisRangeChanged);

    QValueAxis *axisY = new QValueAxis();
    axisY->setTitleText(tr("Value"));
    _chart->addAxis(axisY, Qt::AlignLeft);
    
    // Create cursor line
    _cursorLine = new QGraphicsLineItem(_chart);
    QPen cursorPen(palette().color(QPalette::WindowText), 1, Qt::DashLine);
    _cursorLine->setPen(cursorPen);
    _cursorLine->setZValue(1000); // High Z-value to be on top
    _cursorLine->hide();

    // Dual measurement cursors A and B
    const ThemeColors &tc = ThemeManager::instance().colors();
    _cursorALine = new QGraphicsLineItem(_chart);
    _cursorALine->setPen(QPen(tc.cursorA, 2, Qt::DashLine));
    _cursorALine->setZValue(1100);
    _cursorALine->hide();

    _cursorBLine = new QGraphicsLineItem(_chart);
    _cursorBLine->setPen(QPen(tc.cursorB, 2, Qt::DashLine));
    _cursorBLine->setZValue(1100);
    _cursorBLine->hide();

    // Create Tooltip Box
    _tooltipBox = new QGraphicsRectItem(_chart);
    _tooltipBox->setBrush(QBrush(palette().color(QPalette::ToolTipBase)));
    _tooltipBox->setPen(QPen(palette().color(QPalette::ToolTipText), 1));
    _tooltipBox->setZValue(2000); // Very high Z-value
    _tooltipBox->hide();

    _tooltipText = new QGraphicsTextItem(_tooltipBox);
    _tooltipText->setDefaultTextColor(palette().color(QPalette::ToolTipText));
    _tooltipText->setTextInteractionFlags(Qt::NoTextInteraction);
    _tooltipText->setZValue(2001);

    // Add shadow effect to tooltip box
    QGraphicsDropShadowEffect *shadow = new QGraphicsDropShadowEffect();
    shadow->setBlurRadius(10);
    shadow->setOffset(3, 3);
    shadow->setColor(QColor(0, 0, 0, 80));
    _tooltipBox->setGraphicsEffect(shadow);

    setMouseTracking(true);
    applyTheme(ThemeManager::instance().currentTheme());
}

TimeSeriesVisualization::~TimeSeriesVisualization()
{
}

void TimeSeriesVisualization::retranslateUi()
{
    _chart->setTitle(tr("Time Series Graph"));
    for (QAbstractAxis *axis : _chart->axes())
    {
        if (axis->orientation() == Qt::Horizontal)
            axis->setTitleText(tr("Time [s]"));
        else
            axis->setTitleText(tr("Value"));
    }
}

void TimeSeriesVisualization::addDecodedData(const QMap<GraphSignal*, DecodedSignalData>& newPoints)
{
    for (auto it = newPoints.begin(); it != newPoints.end(); ++it) {
        GraphSignal* signal = it.key();
        if (!_signals.contains(signal)) continue;

        const DecodedSignalData &data = it.value();
        
        _signalBuffers[signal].timestamps.append(data.timestamps);
        _signalBuffers[signal].values.append(data.values);
        _signalBusMap[signal] = data.interfaceId;

        if (_signalBuffers[signal].timestamps.size() > 210000) {
            _signalBuffers[signal].timestamps.remove(0, 10000);
            _signalBuffers[signal].values.remove(0, 10000);
            _syncIndices[signal] = qMax(0, _syncIndices.value(signal, 0) - 10000);
        }
        _dirty = true;
    }
}

void TimeSeriesVisualization::addMessage(const BusMessage &msg)
{
    // Keeping for backwards compatibility if needed directly
    double timestamp = msg.getFloatTimestamp();

    if (_startTime < 0) {
        setGlobalStartTime(timestamp);
    }

    double t = timestamp - _startTime;
    BusInterfaceId msgIfId = msg.getInterfaceId();

    for (GraphSignal *signal : _signals) {
        if (signal->isPresentInMessage(msg)) {
            // Network Context Filtering:
            if (_signalInterfaces.contains(signal)) {
                if (!_signalInterfaces[signal].contains(msgIfId)) {
                    continue;
                }
            }

            double value = signal->extractPhysicalFromMessage(msg);
            
            _signalBuffers[signal].timestamps.append(t);
            _signalBuffers[signal].values.append(value);
            _signalBusMap[signal] = msg.getInterfaceId();

            if (_signalBuffers[signal].timestamps.size() > 210000) {
                _signalBuffers[signal].timestamps.remove(0, 10000);
                _signalBuffers[signal].values.remove(0, 10000);
                _syncIndices[signal] = qMax(0, _syncIndices.value(signal, 0) - 10000);
            }
            _dirty = true;
        }
    }
}

namespace {

constexpr int kMaxRenderedPoints = 4000;

QList<QPointF> buildVisiblePoints(const VisualizationWidget::GraphSignalBuffer &buffer,
                                  double minX, double maxX, int maxPoints)
{
    const auto &ts = buffer.timestamps;
    const auto &vals = buffer.values;
    const int n = static_cast<int>(ts.size());
    if (n == 0) return {};

    auto startIt = std::lower_bound(ts.cbegin(), ts.cend(), minX);
    int startIdx = static_cast<int>(std::distance(ts.cbegin(), startIt));
    if (startIdx > 0) --startIdx;

    auto endIt = std::upper_bound(ts.cbegin() + startIdx, ts.cend(), maxX);
    int endIdx = static_cast<int>(std::distance(ts.cbegin(), endIt));
    if (endIdx < n) ++endIdx;

    const int count = endIdx - startIdx;
    if (count <= 0) return {};

    QList<QPointF> pts;
    if (count <= maxPoints) {
        pts.reserve(count);
        for (int i = startIdx; i < endIdx; ++i) {
            pts.append(QPointF(ts[i], vals[i]));
        }
        return pts;
    }

    const int buckets = qMax(1, maxPoints / 2);
    pts.reserve(buckets * 2);
    for (int b = 0; b < buckets; ++b) {
        const int bStart = startIdx + static_cast<int>((static_cast<int64_t>(b) * count) / buckets);
        const int bEnd = startIdx + static_cast<int>((static_cast<int64_t>(b + 1) * count) / buckets);
        if (bStart >= bEnd) continue;

        int minIdx = bStart;
        int maxIdx = bStart;
        double minV = vals[bStart];
        double maxV = vals[bStart];
        for (int i = bStart + 1; i < bEnd; ++i) {
            const double v = vals[i];
            if (v < minV) { minV = v; minIdx = i; }
            if (v > maxV) { maxV = v; maxIdx = i; }
        }
        if (minIdx == maxIdx) {
            pts.append(QPointF(ts[minIdx], vals[minIdx]));
        } else if (minIdx < maxIdx) {
            pts.append(QPointF(ts[minIdx], vals[minIdx]));
            pts.append(QPointF(ts[maxIdx], vals[maxIdx]));
        } else {
            pts.append(QPointF(ts[maxIdx], vals[maxIdx]));
            pts.append(QPointF(ts[minIdx], vals[minIdx]));
        }
    }
    return pts;
}

} // namespace

void TimeSeriesVisualization::setAutoScroll(bool enabled)
{
    if (_autoScroll == enabled) return;
    _autoScroll = enabled;
    emit autoScrollChanged(_autoScroll);
}

void TimeSeriesVisualization::rebuildSeriesForVisibleRange(double minX, double maxX)
{
    bool anyDecimated = false;
    for (auto it = _seriesMap.begin(); it != _seriesMap.end(); ++it) {
        GraphSignal *sig = it.key();
        QLineSeries *series = it.value();
        const auto &buffer = _signalBuffers[sig];
        const QList<QPointF> pts = buildVisiblePoints(buffer, minX, maxX, kMaxRenderedPoints);
        if (pts.size() < buffer.timestamps.size()) {
            anyDecimated = true;
        }
        series->replace(pts);
        _syncIndices[sig] = buffer.timestamps.size();
    }
    _seriesDecimated = anyDecimated;
}

void TimeSeriesVisualization::onActivated()
{
    if (!_dirty) return;
    _dirty = false;

    double latestT = 0.0;
    for (const auto &buffer : _signalBuffers) {
        if (!buffer.timestamps.isEmpty()) {
            latestT = qMax(latestT, buffer.timestamps.last());
        }
    }

    QValueAxis *axisX = _chart->axes(Qt::Horizontal).isEmpty()
                            ? nullptr
                            : qobject_cast<QValueAxis*>(_chart->axes(Qt::Horizontal).first());

    if (_autoScroll && axisX) {
        _isUpdatingRange = true;
        if (_windowDuration > 0) {
            const double windowSize = static_cast<double>(_windowDuration);
            if (latestT > windowSize) {
                axisX->setRange(latestT - windowSize, latestT);
            } else {
                axisX->setRange(0.0, windowSize);
            }
        } else {
            axisX->setRange(0.0, qMax(10.0, latestT));
        }
        _isUpdatingRange = false;
    }

    const double visMinX = axisX ? axisX->min() : 0.0;
    const double visMaxX = axisX ? axisX->max() : qMax(10.0, latestT);

    for (auto it = _seriesMap.begin(); it != _seriesMap.end(); ++it) {
        GraphSignal *sig = it.key();
        QLineSeries *series = it.value();
        const auto &buffer = _signalBuffers[sig];
        const int syncIdx = _syncIndices.value(sig, 0);
        const int pending = static_cast<int>(buffer.timestamps.size()) - syncIdx;

        if (_seriesDecimated || (series->count() + pending) > kMaxRenderedPoints) {
            const QList<QPointF> pts = buildVisiblePoints(buffer, visMinX, visMaxX, kMaxRenderedPoints);
            series->replace(pts);
            _syncIndices[sig] = buffer.timestamps.size();
            _seriesDecimated = (pts.size() < buffer.timestamps.size());
        } else if (pending > 0) {
            QList<QPointF> points;
            points.reserve(pending);
            for (int i = syncIdx; i < buffer.timestamps.size(); ++i) {
                points.append(QPointF(buffer.timestamps[i], buffer.values[i]));
            }
            series->append(points);
            _syncIndices[sig] = buffer.timestamps.size();
        }
    }

    if (_autoScroll && axisX) {
        updateYAxisRange();
    }
    updateOverlayLines();
}

void TimeSeriesVisualization::setSignalColor(GraphSignal *signal, const QColor &color)
{
    VisualizationWidget::setSignalColor(signal, color);
    if (_seriesMap.contains(signal)) {
        _seriesMap[signal]->setColor(color);
    }
    if (_tracers.contains(signal)) {
        _tracers[signal]->setBrush(color);
    }
}

void TimeSeriesVisualization::updateYAxisRange()
{
    if (_chart->axes(Qt::Vertical).isEmpty() || _seriesMap.isEmpty()) return;

    double minY = DBL_MAX;
    double maxY = -DBL_MAX;
    bool hasData = false;

    QValueAxis *axisX = qobject_cast<QValueAxis*>(_chart->axes(Qt::Horizontal).first());
    double minX = axisX->min();
    double maxX = axisX->max();

    for (auto it = _signalBuffers.begin(); it != _signalBuffers.end(); ++it) {
        const auto &buffer = it.value();
        if (buffer.timestamps.isEmpty()) continue;

        // Binary search to find the first point in the visible window
        auto startIt = std::lower_bound(buffer.timestamps.begin(), buffer.timestamps.end(), minX);
        int startIdx = std::distance(buffer.timestamps.begin(), startIt);

        for (int i = startIdx; i < buffer.timestamps.size(); ++i) {
            double tx = buffer.timestamps[i];
            if (tx > maxX) break; // Optimization: Stop once we exceed visible range
            
            double val = buffer.values[i];
            minY = qMin(minY, val);
            maxY = qMax(maxY, val);
            hasData = true;
        }
    }

    if (hasData) {
        double range = maxY - minY;
        if (range < 0.0001) { // Very small range
            minY -= 0.5;
            maxY += 0.5;
        } else {
            // Apply 10% padding
            minY -= range * 0.1;
            maxY += range * 0.1;
        }
        
        // Stabilize axis by rounding to 4 decimal places to prevent flickering ticks
        minY = std::floor(minY * 10000.0) / 10000.0;
        maxY = std::ceil(maxY * 10000.0) / 10000.0;

        _chart->axes(Qt::Vertical).first()->setRange(minY, maxY);
    }
}

void TimeSeriesVisualization::clear()
{
    for (auto series : _seriesMap.values()) {
        series->clear();
    }
    for (auto it = _signalBuffers.begin(); it != _signalBuffers.end(); ++it) {
        it.value().timestamps.clear();
        it.value().values.clear();
    }
    for (auto it = _syncIndices.begin(); it != _syncIndices.end(); ++it) {
        *it = 0;
    }
    _startTime = -1;
    _dirty = false;
    _seriesDecimated = false;

    _isUpdatingRange = true;
    if (!_chart->axes(Qt::Horizontal).isEmpty()) {
        _chart->axes(Qt::Horizontal).first()->setRange(0, 5); // Fallback range
    }
    if (!_chart->axes(Qt::Vertical).isEmpty()) {
        _chart->axes(Qt::Vertical).first()->setRange(-10, 10);
    }
    _isUpdatingRange = false;
    setAutoScroll(true);
    clearCursors();
    for (auto &tm : _triggerMarkers) {
        delete tm.line;
    }
    _triggerMarkers.clear();
}

void TimeSeriesVisualization::clearSignals()
{
    for (auto series : _seriesMap.values()) {
        _chart->removeSeries(series);
        delete series;
    }
    for (auto tracer : _tracers.values()) {
        delete tracer;
    }
    _tracers.clear();
    _seriesMap.clear();
    _signals.clear();
    _signalBusMap.clear();
    _signalBuffers.clear();
    _syncIndices.clear();
    _startTime = -1;
    _dirty = false;
    _seriesDecimated = false;

    _isUpdatingRange = true;
    if (!_chart->axes(Qt::Horizontal).isEmpty()) {
        _chart->axes(Qt::Horizontal).first()->setRange(0, 5);
    }
    if (!_chart->axes(Qt::Vertical).isEmpty()) {
        _chart->axes(Qt::Vertical).first()->setRange(-10, 10);
    }
    _isUpdatingRange = false;
    setAutoScroll(true);
    clearCursors();
    for (auto &tm : _triggerMarkers) {
        delete tm.line;
    }
    _triggerMarkers.clear();
}

void TimeSeriesVisualization::wheelEvent(QWheelEvent *event)
{
    setAutoScroll(false);
    
    QValueAxis *axisX = qobject_cast<QValueAxis*>(_chart->axes(Qt::Horizontal).first());
    if (axisX) {
        double min = axisX->min();
        double max = axisX->max();
        double center = min + (max - min) * 0.5;
        double factor = (event->angleDelta().y() > 0) ? 0.8 : 1.2;
        
        double newRange = (max - min) * factor;
        const double newMin = center - newRange * 0.5;
        const double newMax = center + newRange * 0.5;
        _isUpdatingRange = true;
        axisX->setRange(newMin, newMax);
        _isUpdatingRange = false;
        if (_seriesDecimated) {
            rebuildSeriesForVisibleRange(newMin, newMax);
        }
    }
    
    updateYAxisRange();
    event->accept();
}

bool TimeSeriesVisualization::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == _chartView || watched == _chartView->viewport()) {
        if (event->type() == QEvent::MouseMove) {
            emit mouseMoved(static_cast<QMouseEvent*>(event));
        } else if (!_cursorsEnabled && watched == _chartView->viewport()) {
            if (event->type() == QEvent::MouseButtonPress) {
                auto *me = static_cast<QMouseEvent*>(event);
                if (me->button() == Qt::LeftButton && !_chart->axes(Qt::Horizontal).isEmpty()) {
                    auto *axisX = qobject_cast<QValueAxis*>(_chart->axes(Qt::Horizontal).first());
                    if (axisX) {
                        _rubberBandDragging = true;
                        _rubberBandPressPos = me->pos();
                        _rubberBandSavedMin = axisX->min();
                        _rubberBandSavedMax = axisX->max();
                        _rubberBandSavedAutoScroll = _autoScroll;
                    }
                }
            } else if (event->type() == QEvent::MouseButtonRelease && _rubberBandDragging) {
                auto *me = static_cast<QMouseEvent*>(event);
                if (me->button() == Qt::LeftButton) {
                    _rubberBandDragging = false;
                    if (qAbs(me->pos().x() - _rubberBandPressPos.x()) < 5) {
                        const double savedMin = _rubberBandSavedMin;
                        const double savedMax = _rubberBandSavedMax;
                        const bool savedAuto = _rubberBandSavedAutoScroll;
                        QTimer::singleShot(0, this, [this, savedMin, savedMax, savedAuto]() {
                            if (_chart->axes(Qt::Horizontal).isEmpty()) return;
                            auto *axisX = qobject_cast<QValueAxis*>(_chart->axes(Qt::Horizontal).first());
                            if (!axisX) return;
                            _isUpdatingRange = true;
                            axisX->setRange(savedMin, savedMax);
                            _isUpdatingRange = false;
                            setAutoScroll(savedAuto);
                            if (_seriesDecimated) {
                                rebuildSeriesForVisibleRange(savedMin, savedMax);
                            }
                            updateYAxisRange();
                            updateOverlayLines();
                        });
                    }
                }
            }
        } else if (_cursorsEnabled && event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent*>(event);
            const QPointF scenePos = _chartView->mapToScene(me->pos());
            const QPointF chartPos = _chart->mapFromScene(scenePos);
            if (_chart->plotArea().contains(chartPos)) {
                const double t = _chart->mapToValue(chartPos).x();
                if (me->button() == Qt::LeftButton && !(me->modifiers() & Qt::ShiftModifier)) {
                    _cursorAT = t;
                    _hasCursorA = true;
                    updateOverlayLines();
                    emitCursorSummary();
                    return true;
                }
                if (me->button() == Qt::RightButton
                    || (me->button() == Qt::LeftButton && (me->modifiers() & Qt::ShiftModifier))) {
                    _cursorBT = t;
                    _hasCursorB = true;
                    updateOverlayLines();
                    emitCursorSummary();
                    return true;
                }
            }
        }
    }
    return VisualizationWidget::eventFilter(watched, event);
}

void TimeSeriesVisualization::zoomIn()
{
    setAutoScroll(false);
    QValueAxis *axisX = qobject_cast<QValueAxis*>(_chart->axes(Qt::Horizontal).first());
    if (axisX) {
        double min = axisX->min();
        double max = axisX->max();
        double newRange = (max - min) * 0.8;
        double center = min + (max - min) * 0.5;
        const double newMin = center - newRange * 0.5;
        const double newMax = center + newRange * 0.5;
        _isUpdatingRange = true;
        axisX->setRange(newMin, newMax);
        _isUpdatingRange = false;
        if (_seriesDecimated) {
            rebuildSeriesForVisibleRange(newMin, newMax);
        }
    }
    updateYAxisRange();
}

void TimeSeriesVisualization::zoomOut()
{
    setAutoScroll(false);
    QValueAxis *axisX = qobject_cast<QValueAxis*>(_chart->axes(Qt::Horizontal).first());
    if (axisX) {
        double min = axisX->min();
        double max = axisX->max();
        double newRange = (max - min) * 1.2;
        double center = min + (max - min) * 0.5;
        const double newMin = center - newRange * 0.5;
        const double newMax = center + newRange * 0.5;
        _isUpdatingRange = true;
        axisX->setRange(newMin, newMax);
        _isUpdatingRange = false;
        if (_seriesDecimated) {
            rebuildSeriesForVisibleRange(newMin, newMax);
        }
    }
    updateYAxisRange();
}

void TimeSeriesVisualization::resetZoom()
{
    setAutoScroll(true);
    _dirty = true;
    onActivated();
}

void TimeSeriesVisualization::setWindowDuration(int seconds)
{
    _windowDuration = seconds;
    setAutoScroll(true);
    _dirty = true;
}

void TimeSeriesVisualization::addSignal(GraphSignal *signal, const BusInterfaceIdList &interfaces)
{
    if (_seriesMap.contains(signal)) return;

    VisualizationWidget::addSignal(signal, interfaces);

    QLineSeries *series = new QLineSeries();
    series->setName(signal->name());
    _chart->addSeries(series);
    
    if (!_chart->axes(Qt::Horizontal).isEmpty()) {
        series->attachAxis(_chart->axes(Qt::Horizontal).first());
    }
    if (!_chart->axes(Qt::Vertical).isEmpty()) {
        series->attachAxis(_chart->axes(Qt::Vertical).first());
    }

    _seriesMap[signal] = series;

    QGraphicsEllipseItem *tracer = new QGraphicsEllipseItem(-4, -4, 8, 8, _chart);
    tracer->setBrush(series->color());
    tracer->setPen(QPen(Qt::white, 1));
    tracer->setZValue(1500);
    tracer->hide();
    _tracers[signal] = tracer;

    // Fix visibility bug: Force auto-scroll so the axis immediately tracks to the new live data point
    setAutoScroll(true);
    _dirty = true;
}

void TimeSeriesVisualization::onAxisRangeChanged(qreal min, qreal max)
{
    if (!_isUpdatingRange) {
        setAutoScroll(false);
        if (_seriesDecimated) {
            rebuildSeriesForVisibleRange(min, max);
        }
        updateYAxisRange();
    }
    updateOverlayLines();
}

void TimeSeriesVisualization::setCursorsEnabled(bool enabled)
{
    _cursorsEnabled = enabled;
    _chartView->setRubberBand(enabled ? QChartView::NoRubberBand : QChartView::HorizontalRubberBand);
    if (!enabled) {
        clearCursors();
    } else {
        emitCursorSummary();
    }
}

void TimeSeriesVisualization::clearCursors()
{
    _hasCursorA = false;
    _hasCursorB = false;
    if (_cursorALine) _cursorALine->hide();
    if (_cursorBLine) _cursorBLine->hide();
    emit cursorsUpdated(QString());
}

void TimeSeriesVisualization::addTriggerMarker(double relSec, const QString &label)
{
    const ThemeColors &tc = ThemeManager::instance().colors();
    auto *line = new QGraphicsLineItem(_chart);
    line->setPen(QPen(tc.triggerMarker, 2, Qt::DashDotLine));
    line->setZValue(1050);
    line->setToolTip(label);
    _triggerMarkers.append({relSec, label, line});
    updateOverlayLines();
}

void TimeSeriesVisualization::updateOverlayLines()
{
    const QRectF area = _chart->plotArea();
    if (area.width() <= 0 || area.height() <= 0 || _chart->axes(Qt::Horizontal).isEmpty()) {
        return;
    }

    auto positionVerticalLine = [&](QGraphicsLineItem *line, double t, bool active) {
        if (!line) return;
        if (!active) {
            line->hide();
            return;
        }
        const QPointF p = _chart->mapToPosition(QPointF(t, 0.0));
        if (p.x() < area.left() || p.x() > area.right()) {
            line->hide();
            return;
        }
        line->setLine(p.x(), area.top(), p.x(), area.bottom());
        line->show();
    };

    positionVerticalLine(_cursorALine, _cursorAT, _cursorsEnabled && _hasCursorA);
    positionVerticalLine(_cursorBLine, _cursorBT, _cursorsEnabled && _hasCursorB);
    for (auto &tm : _triggerMarkers) {
        positionVerticalLine(tm.line, tm.t, true);
    }
}

bool TimeSeriesVisualization::sampleSignalAt(QLineSeries *series, double t, double &outY) const
{
    if (!series) return false;
    const QList<QPointF> pts = series->points();
    if (pts.isEmpty()) return false;
    int left = 0, right = static_cast<int>(pts.size()) - 1;
    while (left < right) {
        const int mid = (left + right) / 2;
        if (pts[mid].x() < t) left = mid + 1;
        else right = mid;
    }
    const int idx = (left > 0 && qAbs(pts[left - 1].x() - t) < qAbs(pts[left].x() - t)) ? left - 1 : left;
    outY = pts[idx].y();
    return true;
}

void TimeSeriesVisualization::emitCursorSummary()
{
    if (!_cursorsEnabled) {
        emit cursorsUpdated(QString());
        return;
    }
    if (!_hasCursorA && !_hasCursorB) {
        emit cursorsUpdated(tr("Cursors: Left-click = A, Right-click / Shift+Click = B"));
        return;
    }

    QStringList parts;
    if (_hasCursorA) parts << QStringLiteral("A: %1 s").arg(_cursorAT, 0, 'f', 4);
    if (_hasCursorB) parts << QStringLiteral("B: %1 s").arg(_cursorBT, 0, 'f', 4);
    if (_hasCursorA && _hasCursorB) {
        const double dt = _cursorBT - _cursorAT;
        parts << QStringLiteral("Δt = %1 s").arg(dt, 0, 'f', 4);
        if (qAbs(dt) > 1e-6) {
            parts << QStringLiteral("1/|Δt| = %1 Hz").arg(1.0 / qAbs(dt), 0, 'f', 2);
        }
        if (!_seriesMap.isEmpty()) {
            auto it = _seriesMap.constBegin();
            double yA = 0.0, yB = 0.0;
            if (sampleSignalAt(it.value(), _cursorAT, yA) && sampleSignalAt(it.value(), _cursorBT, yB)) {
                parts << QStringLiteral("%1: yA=%2, yB=%3, Δy=%4")
                             .arg(it.key()->name())
                             .arg(yA, 0, 'f', 3)
                             .arg(yB, 0, 'f', 3)
                             .arg(yB - yA, 0, 'f', 3);
            }
        }
    }
    emit cursorsUpdated(parts.join(QStringLiteral("   |   ")));
}

void TimeSeriesVisualization::setActive(bool active)
{
    if (active) {
        if (!_updateTimer->isActive()) _updateTimer->start(30);
    } else {
        _updateTimer->stop();
    }
}

void TimeSeriesVisualization::applyTheme(ThemeManager::Theme theme)
{
    const ThemeColors& colors = ThemeManager::instance().colors();
    
    _chart->setBackgroundBrush(colors.graphBackground);
    _chart->setTitleBrush(colors.windowText);
    _chart->legend()->setLabelColor(colors.windowText);

    for (auto axis : _chart->axes()) {
        axis->setLabelsColor(colors.graphAxisText);
        axis->setTitleBrush(colors.graphAxisText);
        if (auto vAxis = qobject_cast<QValueAxis*>(axis)) {
            vAxis->setGridLineColor(colors.graphGrid);
        }
    }

    _cursorLine->setPen(QPen(colors.graphCursor, 1, Qt::DashLine));
    if (_cursorALine) _cursorALine->setPen(QPen(colors.cursorA, 2, Qt::DashLine));
    if (_cursorBLine) _cursorBLine->setPen(QPen(colors.cursorB, 2, Qt::DashLine));
    for (auto &tm : _triggerMarkers) {
        if (tm.line) tm.line->setPen(QPen(colors.triggerMarker, 2, Qt::DashDotLine));
    }
    _tooltipBox->setBrush(QBrush(colors.toolTipBase));
    _tooltipBox->setPen(QPen(colors.toolTipText, 1));
    _tooltipText->setDefaultTextColor(colors.toolTipText);

    if (theme == ThemeManager::Dark) {
        _chart->setTheme(QChart::ChartThemeDark);
    } else {
        _chart->setTheme(QChart::ChartThemeLight);
    }
    
    // Explicitly override background again as ChartTheme might change it
    _chart->setBackgroundBrush(colors.graphBackground);
}
