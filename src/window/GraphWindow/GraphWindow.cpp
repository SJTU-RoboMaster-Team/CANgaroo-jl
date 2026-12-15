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

#include "GraphWindow.h"
#include "ui_GraphWindow.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDomDocument>
#include <QGridLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QSettings>
#include <QShowEvent>
#include <QCloseEvent>
#include <QTreeWidgetItemIterator>
#include <QtCharts/QLegendMarker>
#include <limits>
#include <utility>

#include "core/Backend.h"
#include "core/BusTrace.h"
#include "core/BusMessage.h"
#include "core/Log.h"
#include "core/MeasurementSetup.h"
#include "core/MeasurementNetwork.h"
#include "core/MeasurementInterface.h"
#include "core/ThemeManager.h"
#include "core/TriggerCaptureManager.h"
#include "db/model/CanDbMessage.h"
#include "helpers/appfonts.h"

#include "TimeSeriesVisualization.h"
#include "ScatterVisualization.h"
#include "TextVisualization.h"
#include "GaugeVisualization.h"
#include "CanExpressionHelper.h"

SignalDecoderWorker::SignalDecoderWorker(Backend& backend, QObject* parent)
    : QObject(parent), _backend(backend), _globalStartTime(-1.0)
{
    qRegisterMetaType<QMap<GraphSignal*, DecodedSignalData>>("QMap<GraphSignal*,DecodedSignalData>");
    qRegisterMetaType<QList<GraphSignal*>>("QList<GraphSignal*>");
    qRegisterMetaType<QMap<GraphSignal*,BusInterfaceIdList>>("QMap<GraphSignal*,BusInterfaceIdList>");
}

void SignalDecoderWorker::updateActiveSignals(const QList<GraphSignal*>& activeSignals, const QMap<GraphSignal*, BusInterfaceIdList>& signalInterfaces, double globalStartTime)
{
    QMutexLocker locker(&_mutex);
    _activeSignals = activeSignals;
    _signalInterfaces = signalInterfaces;
    _globalStartTime = globalStartTime;
    updateDecayTimer();
}

void SignalDecoderWorker::clearActiveSignals()
{
    QMutexLocker locker(&_mutex);
    _activeSignals.clear();
    _signalInterfaces.clear();
    _busLoadStates.clear();
    _traceTimeAnchor = -1.0;
    updateDecayTimer();
}

void SignalDecoderWorker::reset()
{
    QMutexLocker locker(&_mutex);
    BusTrace *trace = _backend.getTrace();
    BusTraceBatch tail = trace->readSince(std::numeric_limits<uint64_t>::max(), _traceGeneration, 1);
    if (tail.reset) {
        tail = trace->readSince(std::numeric_limits<uint64_t>::max(), tail.generation, 1);
    }
    _nextSeq = tail.nextSeq;
    _traceGeneration = tail.generation;
    _globalStartTime = -1.0;
    _busLoadStates.clear();
    _traceTimeAnchor = -1.0;
    _pendingDroppedWarn = 0;
}

void SignalDecoderWorker::rewindForWindow(int windowSeconds)
{
    QMutexLocker locker(&_mutex);
    const BusTraceBatch batch = _backend.getTrace()->readRecentWindow(windowSeconds);
    _nextSeq = batch.nextSeq;
    _traceGeneration = batch.generation;
    _globalStartTime = -1.0;
    _busLoadStates.clear();
    _traceTimeAnchor = -1.0;
    _pendingDroppedWarn = 0;
    decodeMessagesLocked(batch.messages);
}

namespace {

constexpr double busLoadWindowSecs = 1.0;
// Bus load is a 1 s moving average, so there is nothing to gain from one sample
// per frame - that produces thousands of chart points per second and stalls the
// GUI thread. 20 Hz is far more than the curve can show.
constexpr double busLoadSampleSecs = 0.05;
constexpr int busLoadSampleMs = 50;
// Bound the per-signal window so a burst cannot grow it without limit.
constexpr int busLoadMaxWindow = 100000;

} // namespace

static uint32_t computeFrameBits(const BusMessage &msg)
{
    uint32_t dlc = msg.getLength();
    uint32_t bits = 47 + (dlc * 8);
    if (msg.isExtended()) bits += 20;
    if (msg.isFD())       bits += 20;
    bits += bits / 5;
    return bits;
}

void SignalDecoderWorker::onTraceAppended()
{
    QMutexLocker locker(&_mutex);
    constexpr int kMaxBatchMessages = 8192;
    for (;;) {
        const BusTraceBatch batch = _backend.getTrace()->readSince(_nextSeq, _traceGeneration, kMaxBatchMessages);
        if (batch.reset) {
            _traceGeneration = batch.generation;
            _globalStartTime = -1.0;
            _busLoadStates.clear();
            _traceTimeAnchor = -1.0;
            _pendingDroppedWarn = 0;
        }
        if (batch.droppedCount > 0) {
            _pendingDroppedWarn += batch.droppedCount;
            if (!_lastDropWarnTimer.isValid() || _lastDropWarnTimer.elapsed() >= 5000) {
                log_warning(tr("Graph decoder lagged behind trace pruning and skipped %1 frame(s).")
                                .arg(_pendingDroppedWarn));
                _pendingDroppedWarn = 0;
                _lastDropWarnTimer.restart();
            }
        }
        _nextSeq = batch.nextSeq;
        if (batch.messages.isEmpty()) {
            break;
        }
        decodeMessagesLocked(batch.messages);
        if (batch.messages.size() < kMaxBatchMessages) {
            break;
        }
    }
}

void SignalDecoderWorker::onTraceCleared()
{
    QMutexLocker locker(&_mutex);
    _globalStartTime = -1.0;
    _busLoadStates.clear();
    _traceTimeAnchor = -1.0;
    _pendingDroppedWarn = 0;
}

void SignalDecoderWorker::decodeMessagesLocked(const QVector<BusMessage> &messages)
{
    if (_activeSignals.isEmpty() || messages.isEmpty()) {
        return;
    }

    if (_globalStartTime < 0.0) {
        _globalStartTime = messages.first().getFloatTimestamp();
    }

    QMap<GraphSignal*, DecodedSignalData> newPoints;
    double batchEndTime = -1.0;

    for (const BusMessage &msg : messages) {
        const BusInterfaceId msgIfId = msg.getInterfaceId();
        const double t = msg.getFloatTimestamp() - _globalStartTime;
        batchEndTime = t;

        for (GraphSignal* signal : _activeSignals) {
            if (signal->isBusLoad()) {
                if (msgIfId != signal->busLoadInterfaceId()) continue;

                auto &state = _busLoadStates[signal];
                state.window.append({t, computeFrameBits(msg)});
                state.bitsInWindow += state.window.last().bits;
                sampleBusLoad(signal, state, t, newPoints);
            } else {
                if (signal->isPresentInMessage(msg)) {
                    const auto itIf = _signalInterfaces.constFind(signal);
                    if (itIf != _signalInterfaces.constEnd() && !itIf->isEmpty()) {
                        const bool isOfflineMsg = !_measurementActive
                            || msgIfId == InvalidBusInterfaceId
                            || _backend.getInterfaceById(msgIfId) == nullptr;
                        if (!isOfflineMsg && !itIf->contains(msgIfId))
                            continue;
                    }
                    if (const auto value = signal->tryExtractPhysicalFromMessage(msg)) {
                        newPoints[signal].interfaceId = msgIfId;
                        newPoints[signal].timestamps.append(t);
                        newPoints[signal].values.append(*value);
                    }
                }
            }
        }
    }

    if (batchEndTime >= 0.0) {
        // A channel that went quiet gets no frames of its own, so age every
        // bus-load window up to the end of the batch. Without this its curve
        // would freeze at the last value instead of falling towards zero.
        for (GraphSignal* signal : _activeSignals) {
            if (!signal->isBusLoad()) continue;
            sampleBusLoad(signal, _busLoadStates[signal], batchEndTime, newPoints);
        }
        _traceTimeAnchor = batchEndTime;
        _sinceTraceTimeAnchor.start();
    }

    if (!newPoints.isEmpty()) {
        emit dataDecoded(newPoints, _globalStartTime);
    }
}

// Ages the rolling window up to t and emits a sample if one is due. Shared by
// the frame path and the idle timer so both decay identically.
void SignalDecoderWorker::sampleBusLoad(GraphSignal *signal, BusLoadState &state, double t,
                                        QMap<GraphSignal*, DecodedSignalData> &newPoints)
{
    // Drop entries that fell out of the rolling window
    const double cutoff = t - busLoadWindowSecs;
    while (state.head < state.window.size() && state.window[state.head].timestamp < cutoff) {
        state.bitsInWindow -= state.window[state.head].bits;
        ++state.head;
    }
    // Reclaim the consumed prefix in one block instead of per frame
    if (state.head > 0 && (state.head * 2 >= state.window.size() || state.window.size() > busLoadMaxWindow)) {
        state.window.remove(0, state.head);
        state.head = 0;
    }

    const unsigned bitrate = signal->busLoadBitrate();
    if (bitrate == 0) return;
    if (state.lastEmit >= 0.0 && t - state.lastEmit < busLoadSampleSecs) return;

    state.lastEmit = t;
    double load = static_cast<double>(state.bitsInWindow)
                  / (static_cast<double>(bitrate) * busLoadWindowSecs) * 100.0;
    if (load > 100.0) load = 100.0;

    newPoints[signal].interfaceId = signal->busLoadInterfaceId();
    newPoints[signal].timestamps.append(t);
    newPoints[signal].values.append(load);
}

// Fires while the whole trace is idle: no messages arrive, so onTraceAppended()
// never runs and only wall-clock time can advance the windows.
void SignalDecoderWorker::onDecayTick()
{
    QMutexLocker locker(&_mutex);

    if (_traceTimeAnchor < 0.0 || _globalStartTime < 0.0) return;

    const double t = _traceTimeAnchor + _sinceTraceTimeAnchor.elapsed() / 1000.0;

    QMap<GraphSignal*, DecodedSignalData> newPoints;
    for (GraphSignal* signal : _activeSignals) {
        if (!signal->isBusLoad()) continue;
        auto it = _busLoadStates.find(signal);
        if (it == _busLoadStates.end()) continue;
        // Nothing left in the window means the curve already reached zero
        if (it->head >= it->window.size() && it->lastEmit >= 0.0
            && it->bitsInWindow == 0 && t - it->lastEmit > busLoadWindowSecs) continue;
        sampleBusLoad(signal, *it, t, newPoints);
    }

    if (!newPoints.isEmpty()) {
        emit dataDecoded(newPoints, _globalStartTime);
    }
}

void SignalDecoderWorker::setMeasurementActive(bool active)
{
    QMutexLocker locker(&_mutex);
    _measurementActive = active;
    if (!active) {
        _traceTimeAnchor = -1.0;
    }
    updateDecayTimer();
}

// Runs in the decoder thread, so the timer is created lazily here rather than in
// the constructor (which executes on the GUI thread before moveToThread()).
void SignalDecoderWorker::updateDecayTimer()
{
    bool needed = _measurementActive
                  && std::any_of(_activeSignals.cbegin(), _activeSignals.cend(),
                                 [](GraphSignal *s) { return s->isBusLoad(); });

    if (needed) {
        if (!_decayTimer) {
            _decayTimer = new QTimer(this);
            connect(_decayTimer, &QTimer::timeout, this, &SignalDecoderWorker::onDecayTick);
        }
        if (!_decayTimer->isActive()) _decayTimer->start(busLoadSampleMs);
    } else if (_decayTimer) {
        _decayTimer->stop();
    }
}

GraphWindow::GraphWindow(QWidget *parent, Backend &backend) :
    ConfigurableWidget(parent),
    ui(new Ui::GraphWindow),
    _backend(backend),
    _activeVisualization(nullptr)
{
    ui->setupUi(this);
    ui->durationSelector->setCurrentIndex(1); // Default to 1 min

    // Keep the chart pane dominant and prevent the right configuration panel
    // from crushing the graph in new windows or narrow docks.
    ui->verticalMainSplitter->setStretchFactor(0, 1);
    ui->verticalMainSplitter->setStretchFactor(1, 0);
    ui->graphSplitter->setMinimumWidth(220);
    ui->tabWidget->setMinimumWidth(220);
    ui->signalTree->setColumnWidth(0, 180);

    setupVisualizations();

    // Connected after setupVisualizations() so the visualizations' own
    // applyTheme() (chart theme) runs first and these colour updates win.
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            [this](ThemeManager::Theme) {
                refreshSignalTreeIcons();
                refreshExpressionIcons();
                updateExpressionErrorTheme();
                updateAutoScrollButtonStyle();
                applyThemeSignalColors();
            });

    connect(ui->viewSelector, &QComboBox::currentIndexChanged, this, &GraphWindow::onViewTypeChanged);
    connect(ui->durationSelector, &QComboBox::currentIndexChanged, this, &GraphWindow::onDurationChanged);
    onDurationChanged(ui->durationSelector->currentIndex());
    connect(ui->clearButton, &QPushButton::clicked, this, &GraphWindow::onClearClicked);
    connect(ui->btnFullReset, &QPushButton::clicked, this, &GraphWindow::onFullResetClicked);
    connect(ui->zoomInButton, &QPushButton::clicked, this, &GraphWindow::onZoomInClicked);
    connect(ui->zoomOutButton, &QPushButton::clicked, this, &GraphWindow::onZoomOutClicked);
    connect(ui->resetZoomButton, &QPushButton::clicked, this, &GraphWindow::on_resetZoomButton_clicked);
    connect(ui->cursorsButton, &QPushButton::toggled, this, &GraphWindow::onCursorsToggled);

    _cursorBarLabel = new QLabel(this);
    _cursorBarLabel->setObjectName(QStringLiteral("cursorBarLabel"));
    _cursorBarLabel->setVisible(false);
    _cursorBarLabel->setContentsMargins(6, 2, 6, 2);
    ui->verticalLayout->insertWidget(1, _cursorBarLabel);

    if (auto *trigMgr = _backend.getTriggerCaptureManager()) {
        connect(trigMgr, &TriggerCaptureManager::triggered, this, &GraphWindow::onTriggerFired);
    }

    // Setup Background Decoder Thread
    _decoderThread = new QThread(this);
    _decoderWorker = new SignalDecoderWorker(_backend);
    _decoderWorker->moveToThread(_decoderThread);

    connect(_decoderThread, &QThread::finished, _decoderWorker, &QObject::deleteLater);
    connect(this, &GraphWindow::activeSignalsUpdated, _decoderWorker, &SignalDecoderWorker::updateActiveSignals);
    connect(this, &GraphWindow::requestDecoderReset, _decoderWorker, &SignalDecoderWorker::reset);
    connect(this, &GraphWindow::requestDecoderRewindForWindow, _decoderWorker, &SignalDecoderWorker::rewindForWindow);
    connect(this, &GraphWindow::measurementActiveChanged, _decoderWorker, &SignalDecoderWorker::setMeasurementActive);
    connect(_backend.getTrace(), &BusTrace::afterAppend, _decoderWorker, &SignalDecoderWorker::onTraceAppended);
    connect(_backend.getTrace(), &BusTrace::afterClear, _decoderWorker, &SignalDecoderWorker::onTraceCleared);
    connect(_backend.getTrace(), &BusTrace::afterClear, this, [this]() {
        _sessionStartTime = -1.0;
        for (auto v : _visualizations) {
            if (v) v->clear();
        }
    });
    connect(_decoderWorker, &SignalDecoderWorker::dataDecoded, this, &GraphWindow::onDecodedDataReady);

    connect(&_backend, &Backend::beginMeasurement, this, &GraphWindow::onResumeMeasurement);
    connect(&_backend, &Backend::endMeasurement, this, &GraphWindow::onPauseMeasurement);

    _decoderThread->start();

    // Dynamic Column Selector for Gauges (Grouped in a container)
    _columnContainer = new QWidget(this);
    QHBoxLayout *colLayout = new QHBoxLayout(_columnContainer);
    colLayout->setContentsMargins(0, 0, 0, 0);
    colLayout->setSpacing(5);

    _columnLabel = new QLabel(tr("Columns:"), _columnContainer);
    _columnSelector = new QComboBox(_columnContainer);
    _columnSelector->addItems({"1", "2", "3", "4"});
    _columnSelector->setCurrentIndex(1); // Default to 2

    colLayout->addWidget(_columnLabel);
    colLayout->addWidget(_columnSelector);
    connect(_columnSelector, &QComboBox::currentIndexChanged, this, &GraphWindow::onColumnSelectorChanged);

    // Insert into toolbar layout (on the far right using a spring/stretch)
    // We use a spring to push the following widgets to the absolute right
    ui->toolbarLayout->addStretch(1);
    ui->toolbarLayout->addWidget(_columnContainer);

    _panelToggleBtn = new QPushButton(tr("Panel"), this);
    _panelToggleBtn->setCheckable(true);
    _panelToggleBtn->setChecked(true);
    _panelToggleBtn->setToolTip(tr("Show or hide the Signals / Expressions side panel"));
    connect(_panelToggleBtn, &QPushButton::toggled, this, &GraphWindow::onPanelToggleClicked);
    ui->toolbarLayout->addWidget(_panelToggleBtn);

    _columnContainer->hide();

    connect(ui->signalSearchEdit, &QLineEdit::textChanged, this, &GraphWindow::onSearchTextChanged);
    connect(ui->btnAddGraph, &QPushButton::clicked, this, &GraphWindow::onAddGraphClicked);
    connect(ui->signalTree, &QTreeWidget::itemChanged, this, &GraphWindow::onSignalItemChanged);
    connect(&_backend, &Backend::onSetupChanged, this, &GraphWindow::populateSignalTree);

    setupExpressionsTab();
    populateSignalTree();

    // Initial view - call this LAST after all UI elements are initialized
    onViewTypeChanged(0);
}

GraphWindow::~GraphWindow()
{
    if (_decoderThread) {
        _decoderThread->quit();
        _decoderThread->wait();
    }
    qDeleteAll(_ownedSignals);
    qDeleteAll(_expressionSignals);
    delete ui;
}

void GraphWindow::applyInitialSplitterSizes(int preferredTabWidth)
{
    if (!ui->tabWidget->isVisible()) return;
    const int total = ui->verticalMainSplitter->width();
    if (total <= 0) return;

    int tabWidth = preferredTabWidth;
    if (tabWidth <= 0) {
        QSettings settings;
        tabWidth = settings.value("GraphWindow/tabWidgetWidth", -1).toInt();
    }

    const int minTab = (total < 560) ? 180 : 220;
    const int maxTab = (total < 560)
                           ? std::max(minTab, static_cast<int>(total * 0.38))
                           : std::max(minTab, std::min(380, static_cast<int>(total * 0.38)));
    if (tabWidth <= 0) {
        tabWidth = std::clamp(static_cast<int>(total * 0.28), minTab, std::min(340, maxTab));
    } else {
        tabWidth = std::clamp(tabWidth, minTab, maxTab);
    }

    const int graphWidth = std::max(1, total - tabWidth);
    ui->verticalMainSplitter->setSizes({graphWidth, tabWidth});
    _splitterInitialized = true;
}

void GraphWindow::showEvent(QShowEvent *event)
{
    ConfigurableWidget::showEvent(event);
    if (!_splitterInitialized) {
        const int xmlWidth = _pendingXmlTabWidth;
        _pendingXmlTabWidth = -1;
        QTimer::singleShot(0, this, [this, xmlWidth]() {
            applyInitialSplitterSizes(xmlWidth);
        });
    }
}

void GraphWindow::closeEvent(QCloseEvent *event)
{
    if (ui->tabWidget->isVisible() && ui->verticalMainSplitter->width() >= 600) {
        QSettings settings;
        settings.setValue("GraphWindow/tabWidgetWidth", ui->tabWidget->width());
    }
    ConfigurableWidget::closeEvent(event);
}

void GraphWindow::retranslateUi()
{
    ui->retranslateUi(this);
    if (_columnLabel) {
        _columnLabel->setText(tr("Columns:"));
    }
    if (_panelToggleBtn) {
        _panelToggleBtn->setText(tr("Panel"));
        _panelToggleBtn->setToolTip(tr("Show or hide the Signals / Expressions side panel"));
    }
    updateAutoScrollButtonStyle();
    const QStringList names = {
        tr("Graph (Time-series)"),
        tr("Scatter Chart"),
        tr("Text"),
        tr("Gauge")
    };
    for (int i = 0; i < names.size() && i < ui->viewSelector->count(); ++i) {
        ui->viewSelector->setItemText(i, names[i]);
    }

    for (VisualizationWidget *visualization : std::as_const(_visualizations)) {
        if (visualization)
            visualization->retranslateUi();
    }

    // Message rows use a placeholder in the "System Node" column.
    for (QTreeWidgetItemIterator it(ui->signalTree); *it; ++it) {
        if ((*it)->data(0, Qt::UserRole + 2).toBool())
            (*it)->setText(3, tr("MSG"));
    }

    if (_exprTab) {
        const int idx = ui->tabWidget->indexOf(_exprTab);
        if (idx >= 0)
            ui->tabWidget->setTabText(idx, tr("Expressions"));
        _exprIdLabel->setText(tr("CAN ID:"));
        _exprExtCheck->setText(tr("EFF"));
        _exprExtCheck->setToolTip(tr("Extended 29-bit CAN ID"));
        _exprUnitLabel->setText(tr("Unit:"));
        _exprUnitEdit->setPlaceholderText(tr("rpm"));
        _exprFormulaLabel->setText(tr("Expr:"));
        _exprFormulaEdit->setPlaceholderText(tr("e.g. f32(0) or i16be(2) * 0.1"));
        _exprFormulaEdit->setToolTip(tr("Supported: u8/i8/u16/i16/u32/i32/f32/f64 (le/be, bare defaults to le),\n"
                                        "b[i], bit(byte,bit), bits(start,len), sbits(start,len), dlc,\n"
                                        "+ - * / % & | ^ << >>, abs/min/max/clamp/rad2deg/deg2rad"));
        _exprNameLabel->setText(tr("Name:"));
        _exprNameEdit->setPlaceholderText(tr("Optional display name"));
        if (_exprHelper) _exprHelper->retranslateUi();
        _exprAddBtn->setText(_editingExprSignal ? tr("Update") : tr("Add"));
        _exprCancelBtn->setText(tr("Cancel"));
        _exprEditBtn->setText(tr("Edit"));
        _exprRemoveBtn->setText(tr("Remove"));
        _exprTree->setHeaderLabels({tr("Name"), tr("CAN ID"), tr("Expression"), tr("Value")});
    }
}

void GraphWindow::setupVisualizations()
{
    // Add visualizations to list and stacked widget
    _visualizations.append(new TimeSeriesVisualization(ui->stackedWidget, _backend));
    _visualizations.append(new ScatterVisualization(ui->stackedWidget, _backend));
    _visualizations.append(new TextVisualization(ui->stackedWidget, _backend));
    _visualizations.append(new GaugeVisualization(ui->stackedWidget, _backend));

    QStringList names = {tr("Graph (Time-series)"), tr("Scatter Chart"), tr("Text"), tr("Gauge")};
    for (int i = 0; i < _visualizations.size(); ++i) {
        ui->stackedWidget->addWidget(_visualizations[i]);
        ui->viewSelector->addItem(names[i]);

        // Connect mouse move for visualizations that support it
        if (auto tsv = qobject_cast<TimeSeriesVisualization*>(_visualizations[i])) {
            connect(tsv, &TimeSeriesVisualization::mouseMoved, this, &GraphWindow::onMouseMove);
            connect(tsv, &TimeSeriesVisualization::cursorsUpdated, this, &GraphWindow::onCursorsUpdated);
            connect(tsv, &TimeSeriesVisualization::autoScrollChanged, this, &GraphWindow::onAutoScrollChanged);
            connectLegendMarkers(tsv);
        } else if (auto sv = qobject_cast<ScatterVisualization*>(_visualizations[i])) {
            connect(sv, &ScatterVisualization::mouseMoved, this, &GraphWindow::onMouseMove);
            connectLegendMarkers(sv);
        }
    }
}

void GraphWindow::connectLegendMarkers(VisualizationWidget* v)
{
    QChart *chart = nullptr;
    if (auto tsv = qobject_cast<TimeSeriesVisualization*>(v)) chart = tsv->chart();
    else if (auto sv = qobject_cast<ScatterVisualization*>(v)) chart = sv->chart();

    if (chart) {
        for (auto marker : chart->legend()->markers()) {
            disconnect(marker, &QLegendMarker::clicked, this, &GraphWindow::onLegendMarkerClicked);
            connect(marker, &QLegendMarker::clicked, this, &GraphWindow::onLegendMarkerClicked);
        }
    }
}

void GraphWindow::onViewTypeChanged(int index)
{
    if (index >= 0 && index < _visualizations.size()) {
        _activeVisualization = _visualizations[index];

        ui->stackedWidget->setCurrentWidget(_activeVisualization);

        updateVisualizationActivation();
        _activeVisualization->onActivated();

        // Show column selector only for Gauge view (index 3)
        bool isGauge = (index == 3);
        if (_columnContainer) _columnContainer->setVisible(isGauge);
    }
}

void GraphWindow::onDurationChanged(int index)
{
    int seconds = 0;
    switch (index) {
        case 1: seconds = 60; break;
        case 2: seconds = 300; break;
        case 3: seconds = 600; break;
        case 4: seconds = 900; break;
        case 5: seconds = 1800; break;
        default: seconds = 0; break;
    }

    for (auto v : _visualizations) {
        v->setWindowDuration(seconds);
    }

    if (_activeVisualization) {
        _activeVisualization->onActivated();
    }
}

void GraphWindow::onClearClicked()
{
    clearGraphData();
}

void GraphWindow::clearGraphData()
{
    _sessionStartTime = -1.0;
    for (auto v : _visualizations) {
        v->clear();
    }
    emit requestDecoderReset();
}

void GraphWindow::resetGraphView()
{
    clearGraphData();

    // Clear signals from ALL visualizations
    for (auto v : _visualizations) {
        v->clearSignals();
    }

    if (_exprTree) {
        _exprTree->blockSignals(true);
        for (int i = 0; i < _exprTree->topLevelItemCount(); ++i) {
            _exprTree->topLevelItem(i)->setCheckState(0, Qt::Unchecked);
            _exprTree->topLevelItem(i)->setText(3, QStringLiteral("—"));
        }
        _exprTree->blockSignals(false);
    }

    if (_activeVisualization) _activeVisualization->resetZoom();
    notifyWorkerActiveSignals();
}

void GraphWindow::onZoomInClicked()
{
    if (_activeVisualization) _activeVisualization->zoomIn();
}

void GraphWindow::onZoomOutClicked()
{
    if (_activeVisualization) _activeVisualization->zoomOut();
}

void GraphWindow::onFullResetClicked()
{
    resetGraphView();
}

void GraphWindow::on_resetZoomButton_clicked()
{
    if (_activeVisualization) _activeVisualization->resetZoom();
}

void GraphWindow::notifyWorkerActiveSignals()
{
    QList<GraphSignal*> allActive;
    QMap<GraphSignal*, BusInterfaceIdList> allInterfaces;

    if (_activeVisualization) {
        allActive = _activeVisualization->getSignals();
        for (auto sig : allActive) {
            allInterfaces[sig] = _activeVisualization->getSignalInterfaces(sig);
        }
    }

    emit activeSignalsUpdated(allActive, allInterfaces, _sessionStartTime);
}

void GraphWindow::onDecodedDataReady(const QMap<GraphSignal*, DecodedSignalData>& newPoints, double globalStartTime)
{
    if (_sessionStartTime < 0 && globalStartTime >= 0) {
        _sessionStartTime = globalStartTime;
        for (auto v : _visualizations) {
            v->setGlobalStartTime(_sessionStartTime);
        }
    }

    for (auto v : _visualizations) {
        v->addDecodedData(newPoints);
    }
    updateExpressionLiveValues(newPoints);
    // In offline mode (import / replay without live measurement), timers are
    // paused, so push decoded points to the active chart immediately.
    if (!_measurementActive && _activeVisualization) {
        _activeVisualization->onActivated();
    }
}

void GraphWindow::onMouseMove(QMouseEvent *event)
{
    auto tsv = qobject_cast<TimeSeriesVisualization*>(_activeVisualization);

    if (!tsv) {
        return; // Only support tooltips for Time Series currently
    }

    QChartView *view = tsv->chartView();
    QChart *chart = tsv->chart();
    QGraphicsLineItem *cursor = tsv->cursorLine();
    QGraphicsRectItem *tooltipBox = tsv->tooltipBox();
    QGraphicsTextItem *tooltipText = tsv->tooltipText();

    // Mapping from viewport to chart coordinates
    QPointF scenePos = view->mapToScene(event->pos());
    QPointF chartPos = chart->mapFromScene(scenePos);

    if (!chart->plotArea().contains(chartPos)) {
        cursor->hide();
        tooltipBox->hide();
        for (auto tracer : tsv->tracers().values()) tracer->hide();
        return;
    }

    double t = chart->mapToValue(chartPos).x();

    // Update cursor line (position is in chart coordinates)
    cursor->setLine(chartPos.x(), chart->plotArea().top(), chartPos.x(), chart->plotArea().bottom());
    cursor->show();

    // Absolute or relative timestamp (fixes 1970-01-01 in offline replay/import)
    const double baseSec = _backend.isMeasurementRunning()
                               ? _backend.getTimestampAtMeasurementStart()
                               : _sessionStartTime;
    QString timeStr;
    if (baseSec > 1000000000.0) {
        const qint64 currentMs = static_cast<qint64>((baseSec + t) * 1000.0);
        timeStr = QDateTime::fromMSecsSinceEpoch(currentMs).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz t"));
    } else {
        timeStr = QStringLiteral("+%1 s").arg(t, 0, 'f', 4);
    }

    const ThemeColors &tipColors = ThemeManager::instance().colors();
    const QString tipBg = tipColors.toolTipBase.name();
    const QString tipFg = tipColors.toolTipText.name();
    QString html = QStringLiteral("<div style=\"font-family:'%1'; font-size: 11px; padding: 5px; "
                                  "background: %2; color: %3;\">"
                                  "<b>%4</b><br/><br/>")
                       .arg(AppFonts::uiFamily())
                       .arg(tipBg)
                       .arg(tipFg)
                       .arg(timeStr);

    bool foundAny = false;

    auto seriesMap = tsv->seriesMap();
    auto tracers = tsv->tracers();
    for (auto it = seriesMap.begin(); it != seriesMap.end(); ++it) {
        GraphSignal *sig = it.key();
        QXYSeries *series = it.value();
        QGraphicsEllipseItem *tracer = tracers.value(sig);

        const QList<QPointF> points = series->points();
        if (points.isEmpty()) { if (tracer) tracer->hide(); continue; }

        int left = 0, right = points.size() - 1;
        while (left < right) {
            int mid = (left + right) / 2;
            if (points[mid].x() < t) left = mid + 1;
            else right = mid;
        }
        int nearestIdx = (left > 0 && qAbs(points[left-1].x() - t) < qAbs(points[left].x() - t)) ? left - 1 : left;

        QValueAxis *axisX = qobject_cast<QValueAxis*>(chart->axes(Qt::Horizontal).first());
        double xRange = axisX->max() - axisX->min();

        if (qAbs(points[nearestIdx].x() - t) < xRange * 0.1) {
            html += QString("<span style='color:%1; font-size: 14px;'>●</span> (Bus %2) %3: <b>%4</b> %5<br/>")
                    .arg(series->color().name()).arg(tsv->getBusId(sig)).arg(sig->name())
                    .arg(points[nearestIdx].y(), 0, 'f', 2).arg(sig->unit());
            foundAny = true;
            if (tracer) { tracer->setPos(chart->mapToPosition(points[nearestIdx])); tracer->show(); }
        } else { if (tracer) tracer->hide(); }
    }

    html += "</div>";

    if (foundAny) {
        tooltipText->setHtml(html);
        QRectF textRect = tooltipText->boundingRect();
        tooltipBox->setRect(0, 0, textRect.width() + 4, textRect.height() + 4);
        QPointF tooltipPos = chartPos + QPointF(15, -textRect.height() - 15);
        if (tooltipPos.x() + tooltipBox->rect().width() > chart->plotArea().right()) tooltipPos.setX(chartPos.x() - tooltipBox->rect().width() - 15);
        if (tooltipPos.y() < chart->plotArea().top()) tooltipPos.setY(chartPos.y() + 15);
        tooltipBox->setPos(tooltipPos);
        tooltipBox->show();
    } else {
        tooltipBox->hide();
    }
}

void GraphWindow::onLegendMarkerClicked()
{
    if (!_activeVisualization) return;

    QLegendMarker* marker = qobject_cast<QLegendMarker*>(sender());
    if (!marker) return;

    QXYSeries *series = qobject_cast<QXYSeries*>(marker->series());
    if (!series) return;

    // Find the signal associated with this series
    GraphSignal *targetSignal = nullptr;
    for (auto v : _visualizations) {
        if (!v) continue;
        if (auto tsv = qobject_cast<TimeSeriesVisualization*>(v)) {
            auto seriesMap = tsv->seriesMap();
            for (auto it = seriesMap.begin(); it != seriesMap.end(); ++it) {
                if (it.value() == series) { targetSignal = it.key(); break; }
            }
        }
        if (targetSignal) break;
    }

    if (targetSignal) {
        QColor color = QColorDialog::getColor(series->color(), this, "Select Signal Color");
        if (color.isValid()) {
            for (auto v : _visualizations) {
                if (v) v->setSignalColor(targetSignal, color);
            }
            // Keep the tree swatch in sync with an explicit colour choice, and
            // mark it so a later theme switch does not replace it.
            bool matched = false;
            QTreeWidgetItemIterator it(ui->signalTree);
            while (*it) {
                auto *sig = static_cast<GraphSignal*>((*it)->data(0, Qt::UserRole).value<void*>());
                if (sig == targetSignal) {
                    QPixmap pix(12, 12);
                    pix.fill(color);
                    (*it)->setIcon(0, QIcon(pix));
                    (*it)->setData(0, Qt::UserRole + 4, color);
                    matched = true;
                    break;
                }
                ++it;
            }
            if (!matched && _exprTree) {
                for (int i = 0; i < _exprTree->topLevelItemCount(); ++i) {
                    QTreeWidgetItem *item = _exprTree->topLevelItem(i);
                    auto *sig = static_cast<GraphSignal*>(item->data(0, Qt::UserRole).value<void*>());
                    if (sig == targetSignal) {
                        QPixmap pix(12, 12);
                        pix.fill(color);
                        item->setIcon(0, QIcon(pix));
                        item->setData(0, Qt::UserRole + 4, color);
                        break;
                    }
                }
            }
        }
    }
}

void GraphWindow::onColumnSelectorChanged(int index)
{
    for (auto *v : _visualizations)
    {
        if (auto *gv = qobject_cast<GaugeVisualization*>(v))
        {
            gv->setColumnCount(index + 1);
            break;
        }
    }
}

bool GraphWindow::saveXML(Backend &backend, QDomDocument &xml, QDomElement &root)
{
    if (!ConfigurableWidget::saveXML(backend, xml, root)) { return false; }
    root.setAttribute("type", "GraphWindow");
    root.setAttribute("viewType", ui->viewSelector->currentIndex());
    root.setAttribute("tabWidgetWidth", ui->tabWidget->width());
    root.setAttribute("duration", ui->durationSelector->currentIndex());

    // Save active signals from the current visualization
    QList<GraphSignal*> activeSignals;
    QMap<GraphSignal*, QColor> signalColors;
    if (_activeVisualization) {
        activeSignals = _activeVisualization->getSignals();
        for (GraphSignal *gs : activeSignals)
            signalColors[gs] = _activeVisualization->getSignalColor(gs);
    }

    if (!activeSignals.isEmpty()) {
        QDomElement signalsEl = xml.createElement("signals");
        bool hasNonExpr = false;

        for (GraphSignal *gs : activeSignals) {
            if (gs->isExpression()) continue;
            hasNonExpr = true;
            QDomElement sigEl = xml.createElement("signal");
            if (gs->isBusLoad()) {
                sigEl.setAttribute("type", "busload");
                sigEl.setAttribute("name", gs->name());
            } else {
                sigEl.setAttribute("type", "can");
                sigEl.setAttribute("parent", gs->parentName());
                sigEl.setAttribute("name", gs->name());
            }
            sigEl.setAttribute("color", signalColors.value(gs, QColor()).name());
            signalsEl.appendChild(sigEl);
        }
        if (hasNonExpr)
            root.appendChild(signalsEl);
    }

    if (_exprTree && _exprTree->topLevelItemCount() > 0) {
        QDomElement exprsEl = xml.createElement("expressions");
        root.appendChild(exprsEl);
        for (int i = 0; i < _exprTree->topLevelItemCount(); ++i) {
            QTreeWidgetItem *item = _exprTree->topLevelItem(i);
            auto *gs = static_cast<GraphSignal*>(item->data(0, Qt::UserRole).value<void*>());
            if (!gs || !gs->isExpression()) continue;
            QDomElement exEl = xml.createElement("expression");
            exEl.setAttribute("canId", QStringLiteral("0x%1").arg(gs->expressionCanId(), 0, 16));
            exEl.setAttribute("extended", gs->expressionIsExtended() ? "1" : "0");
            exEl.setAttribute("expr", gs->expressionSource());
            exEl.setAttribute("name", item->data(0, Qt::UserRole + 5).toString());
            exEl.setAttribute("unit", gs->unit());
            exEl.setAttribute("enabled", item->checkState(0) == Qt::Checked ? "1" : "0");
            const QVariant explicitColor = item->data(0, Qt::UserRole + 4);
            if (explicitColor.isValid())
                exEl.setAttribute("color", explicitColor.value<QColor>().name());
            exprsEl.appendChild(exEl);
        }
    }

    return true;
}

bool GraphWindow::loadXML(Backend &backend, QDomElement &el)
{
    if (!ConfigurableWidget::loadXML(backend, el)) { return false; }
    int index = el.attribute("viewType", "0").toInt();
    ui->viewSelector->setCurrentIndex(index);
    const int tabWidth = el.attribute("tabWidgetWidth", "-1").toInt();
    if (tabWidth > 0)
    {
        _pendingXmlTabWidth = tabWidth;
        if (isVisible()) {
            QTimer::singleShot(0, this, [this, tabWidth]() {
                applyInitialSplitterSizes(tabWidth);
            });
        }
    }
    const int duration = el.attribute("duration", "1").toInt();
    ui->durationSelector->setCurrentIndex(duration);

    _pendingSignals.clear();
    QDomElement signalsEl = el.firstChildElement("signals");
    QDomNodeList sigNodes = signalsEl.elementsByTagName("signal");
    for (int i = 0; i < sigNodes.count(); ++i) {
        QDomElement sigEl = sigNodes.at(i).toElement();
        PendingSignal ps;
        ps.type   = sigEl.attribute("type");
        ps.parent = sigEl.attribute("parent");
        ps.name   = sigEl.attribute("name");
        ps.color  = QColor(sigEl.attribute("color"));
        _pendingSignals.append(ps);
    }

    // Restore user watch expressions
    if (_exprTree) {
        QMetaObject::invokeMethod(_decoderWorker, "clearActiveSignals", Qt::BlockingQueuedConnection);
        for (auto v : _visualizations) v->clearSignals();
        _exprTree->blockSignals(true);
        _exprTree->clear();
        qDeleteAll(_expressionSignals);
        _expressionSignals.clear();
        _editingExprSignal = nullptr;

        QDomElement exprsEl = el.firstChildElement("expressions");
        QDomNodeList exNodes = exprsEl.elementsByTagName("expression");
        for (int i = 0; i < exNodes.count(); ++i) {
            QDomElement exEl = exNodes.at(i).toElement();
            bool idOk = false;
            const uint32_t canId = exEl.attribute("canId").toUInt(&idOk, 0);
            if (!idOk) continue;
            const bool isExt = exEl.attribute("extended", "0").toInt() != 0;
            const QString exprStr = exEl.attribute("expr");
            auto compiled = CanExpression::compile(exprStr);
            if (!compiled.ok()) continue;

            const QString customName = exEl.attribute("name");
            const QString unit = exEl.attribute("unit");
            const bool enabled = exEl.attribute("enabled", "1").toInt() != 0;
            const QColor savedColor = exEl.hasAttribute("color") ? QColor(exEl.attribute("color")) : QColor();

            auto *gs = new GraphSignal(canId, isExt, customName, unit, compiled.expr);
            _expressionSignals.append(gs);
            const int chIdx = static_cast<int>(_expressionSignals.size() - 1);
            addExpressionRow(gs, enabled, savedColor, chIdx);
        }
        _exprTree->blockSignals(false);
        rebuildActiveSignals(false);
    }

    return true;
}

void GraphWindow::applyPendingSignals()
{
    if (_pendingSignals.isEmpty()) return;

    // Match each pending signal to a tree item by identity
    QTreeWidgetItemIterator it(ui->signalTree);
    while (*it) {
        QTreeWidgetItem *item = *it;
        void *ptr = item->data(0, Qt::UserRole).value<void*>();
        if (ptr) {
            GraphSignal *gs = static_cast<GraphSignal*>(ptr);
            for (const PendingSignal &ps : std::as_const(_pendingSignals)) {
                bool match = false;
                if (ps.type == "busload" && gs->isBusLoad())
                    match = (gs->name() == ps.name);
                else if (ps.type == "can" && !gs->isBusLoad())
                    match = (gs->name() == ps.name && gs->parentName() == ps.parent);

                if (match) {
                    item->setCheckState(0, Qt::Checked);
                    // Restore an explicit (saved/user) colour on the item icon
                    // so onAddGraphClicked picks it up. Without one, the themed
                    // channel swatch stays and follows later theme switches.
                    if (ps.color.isValid()) {
                        QPixmap pix(12, 12);
                        pix.fill(ps.color);
                        item->setIcon(0, QIcon(pix));
                        item->setData(0, Qt::UserRole + 4, ps.color);
                    }
                    break;
                }
            }
        }
        ++it;
    }

    _pendingSignals.clear();
    onAddGraphClicked();
}

void GraphWindow::onResumeMeasurement()
{
    if (!_backend.isPreservingTrace()) {
        clearGraphData();
    }
    _measurementActive = true;
    updateVisualizationActivation();
    emit measurementActiveChanged(true);
}

void GraphWindow::onPauseMeasurement()
{
    _measurementActive = false;
    updateVisualizationActivation();
    emit measurementActiveChanged(false);
}

void GraphWindow::onCursorsToggled(bool enabled)
{
    for (auto *v : _visualizations) {
        if (auto *tsv = qobject_cast<TimeSeriesVisualization*>(v)) {
            tsv->setCursorsEnabled(enabled);
        }
    }
    if (!enabled && _cursorBarLabel) {
        _cursorBarLabel->setVisible(false);
    }
}

void GraphWindow::onCursorsUpdated(const QString &summary)
{
    if (!_cursorBarLabel) return;
    _cursorBarLabel->setText(summary);
    _cursorBarLabel->setVisible(!summary.isEmpty());
}

void GraphWindow::onTriggerFired(const QString &reason, double timestampSec)
{
    if (_sessionStartTime < 0.0) {
        return;
    }
    const double relSec = timestampSec - _sessionStartTime;
    for (auto *v : _visualizations) {
        if (auto *tsv = qobject_cast<TimeSeriesVisualization*>(v)) {
            tsv->addTriggerMarker(relSec, reason);
        }
    }
}

void GraphWindow::onAutoScrollChanged(bool active)
{
    _autoScrollActive = active;
    updateAutoScrollButtonStyle();
}

void GraphWindow::updateAutoScrollButtonStyle()
{
    if (!ui || !ui->resetZoomButton) return;
    if (_autoScrollActive) {
        ui->resetZoomButton->setText(tr("Reset Zoom"));
        ui->resetZoomButton->setToolTip(tr("Reset zoom and re-enable auto scroll"));
        ui->resetZoomButton->setStyleSheet(QString());
    } else {
        const ThemeColors &tc = ThemeManager::instance().colors();
        ui->resetZoomButton->setText(tr("Resume Follow"));
        ui->resetZoomButton->setToolTip(tr("Auto-scroll is paused (zoomed/scrolled). Click to reset zoom and resume live follow."));
        ui->resetZoomButton->setStyleSheet(
            QStringLiteral("QPushButton { background-color: %1; color: %2; border: 1px solid %3; font-weight: 600; }"
                           "QPushButton:hover { background-color: %4; }")
                .arg(tc.accent.name(), tc.onAccent.name(), tc.accent.name(), tc.accentHover.name()));
    }
}

void GraphWindow::onPanelToggleClicked(bool visible)
{
    ui->tabWidget->setVisible(visible);
    if (visible) {
        QTimer::singleShot(0, this, [this]() {
            applyInitialSplitterSizes();
        });
    }
}

// Only the visualization on screen needs its periodic chart sync running.
// Hidden ones keep buffering decoded points and catch up in onActivated().
void GraphWindow::updateVisualizationActivation()
{
    for (auto v : _visualizations) {
        v->setActive(_measurementActive && v == _activeVisualization);
    }
}

void GraphWindow::populateSignalTree()
{
    // Snapshot currently active signals before clearing, so they survive setup changes.
    if (_pendingSignals.isEmpty() && _activeVisualization) {
        for (GraphSignal *gs : _activeVisualization->getSignals()) {
            if (gs->isExpression()) continue;
            PendingSignal ps;
            ps.color = _activeVisualization->getSignalColor(gs);
            if (gs->isBusLoad()) {
                ps.type = QStringLiteral("busload");
                ps.name = gs->name();
            } else {
                ps.type   = QStringLiteral("can");
                ps.parent = gs->parentName();
                ps.name   = gs->name();
            }
            _pendingSignals.append(ps);
        }
    }

    ui->signalTree->blockSignals(true);
    ui->signalTree->clear();

    // Synchronously drain the worker's signal list before freeing GraphSignal objects.
    // BlockingQueuedConnection ensures onTraceAppended cannot run with stale pointers.
    QMetaObject::invokeMethod(_decoderWorker, "clearActiveSignals", Qt::BlockingQueuedConnection);

    for (auto v : _visualizations) v->clearSignals();
    qDeleteAll(_ownedSignals);
    _ownedSignals.clear();

    MeasurementSetup &setup = _backend.getSetup();

    auto addSignalItem = [&](QTreeWidgetItem *parentItem, GraphSignal *gs,
                              const QString &sigName, const QString &msgName,
                              const QString &details, const QString &comment,
                              const QVariant &interfaceData)
    {
        QTreeWidgetItem *sigItem = new QTreeWidgetItem(parentItem);
        sigItem->setText(0, QString("[%1] %2").arg(msgName).arg(sigName));

        sigItem->setText(1, details);
        sigItem->setText(2, comment);
        sigItem->setCheckState(0, Qt::Unchecked);
        sigItem->setData(0, Qt::UserRole, QVariant::fromValue(static_cast<void*>(gs)));
        sigItem->setData(0, Qt::UserRole + 1, interfaceData);

        QPixmap pix(12, 12);
        const auto &signalChannels = ThemeManager::instance().colors().channels;
        const int channelIndex = int(qHash(sigName) % uint(signalChannels.size()));
        pix.fill(signalChannels[channelIndex]);
        sigItem->setIcon(0, QIcon(pix));
        // Remember the channel index so theme switches can recolour the swatch
        // without rebuilding the tree.
        sigItem->setData(0, Qt::UserRole + 3, channelIndex);
    };

    QTreeWidgetItem *virtRoot = nullptr;

    auto addDatabaseToTree = [&](QTreeWidgetItem *root, const pCanDb &db,
                                 const QVariant &interfaceData)
    {
        for (CanDbMessage *msg : db->getMessageList().values()) {
            QString msgName = msg->getName().trimmed();
            if (msgName.isEmpty())
                msgName = "MSG_" + QString::number(msg->getRaw_id(), 16).toUpper();

            QTreeWidgetItem *msgItem = new QTreeWidgetItem(root);
            msgItem->setText(0, QString("%1 (0x%2)").arg(msgName).arg(msg->getRaw_id(), 0, 16));
            msgItem->setText(3, tr("MSG"));
            msgItem->setData(0, Qt::UserRole + 2, true); // marks a message row (no GraphSignal)
            msgItem->setCheckState(0, Qt::Unchecked);

            QPixmap msgPix(12, 12);
            msgPix.fill(ThemeManager::instance().colors().inkMuted);
            msgItem->setIcon(0, QIcon(msgPix));

            for (CanDbSignal *sig : msg->getSignals()) {
                auto *gs = new GraphSignal(sig);
                _ownedSignals.append(gs);

                QString sigName = sig->name().trimmed();
                if (sigName.isEmpty()) sigName = "Signal";

                QString details = QString("%1 | %2..%3 %4")
                    .arg(sig->isUnsigned() ? tr("Unsigned") : tr("Signed"))
                    .arg(sig->getMinimumValue())
                    .arg(sig->getMaximumValue())
                    .arg(sig->getUnit());

                addSignalItem(msgItem, gs, sigName, msgName,
                              details, sig->comment(), interfaceData);
            }
        }
    };

    for (MeasurementNetwork *network : setup.getNetworks()) {
        BusInterfaceIdList interfaces = network->getReferencedBusInterfaces();
        QVariant interfaceData = QVariant::fromValue(interfaces);

        // ── CAN signals ──────────────────────────────────────────────
        if (!network->_canDbs.isEmpty()) {
            QTreeWidgetItem *canRoot = new QTreeWidgetItem(ui->signalTree);
            canRoot->setText(0, tr("CAN — %1").arg(network->name()));
            canRoot->setExpanded(true);

            for (pCanDb db : network->_canDbs) {
                addDatabaseToTree(canRoot, db, interfaceData);
            }
        }

        // ── Virtual signals (Bus Load) ────────────────────────────────
        for (MeasurementInterface *mi : network->interfaces()) {
            const unsigned bitrate = mi->bitrate();
            if (bitrate == 0) continue;

            BusInterfaceId ifId = mi->busInterface();
            QString ifName = _backend.getInterfaceName(ifId);
            QString label = tr("Bus Load — %1").arg(ifName.isEmpty() ? QString::number(ifId) : ifName);

            auto *gs = new GraphSignal(ifId, bitrate, label);
            _ownedSignals.append(gs);

            if (!virtRoot) {
                virtRoot = new QTreeWidgetItem(ui->signalTree);
                virtRoot->setText(0, tr("Virtual"));
                virtRoot->setExpanded(true);
            }

            QTreeWidgetItem *sigItem = new QTreeWidgetItem(virtRoot);
            sigItem->setText(0, label);
            sigItem->setText(1, tr("0..100 %"));
            sigItem->setText(2, tr("1 s rolling window"));
            sigItem->setCheckState(0, Qt::Unchecked);
            sigItem->setData(0, Qt::UserRole, QVariant::fromValue(static_cast<void*>(gs)));
            sigItem->setData(0, Qt::UserRole + 1, QVariant::fromValue(BusInterfaceIdList{ifId}));

            QPixmap pix(12, 12);
            pix.fill(ThemeManager::instance().colors().statusWarning);
            sigItem->setIcon(0, QIcon(pix));
        }
    }

    // ── Built-in motor database (generated from the Motor View configuration) ──
    if (pCanDb motorDb = _backend.getMotorDb()) {
        QTreeWidgetItem *motorRoot = new QTreeWidgetItem(ui->signalTree);
        motorRoot->setText(0, tr("Motor (built-in)"));
        motorRoot->setExpanded(true);
        // Motor frames are not bound to one network: accept every interface.
        addDatabaseToTree(motorRoot, motorDb, QVariant::fromValue(BusInterfaceIdList{}));
    }

    ui->signalTree->blockSignals(false);

    if (!_pendingSignals.isEmpty())
        QTimer::singleShot(0, this, &GraphWindow::applyPendingSignals);
    else if (!_expressionSignals.isEmpty())
        rebuildActiveSignals(false);
}

void GraphWindow::refreshSignalTreeIcons()
{
    const ThemeColors &colors = ThemeManager::instance().colors();
    const int channelCount = int(colors.channels.size());
    if (channelCount <= 0)
        return;

    QTreeWidgetItemIterator it(ui->signalTree);
    while (*it) {
        QTreeWidgetItem *item = *it;
        if (item->data(0, Qt::UserRole + 2).toBool()) {
            // Message row: neutral swatch.
            QPixmap pix(12, 12);
            pix.fill(colors.inkMuted);
            item->setIcon(0, QIcon(pix));
        } else if (!item->data(0, Qt::UserRole + 4).isValid()) {
            // Explicit user/saved colours (UserRole + 4) are kept as-is.
            void *ptr = item->data(0, Qt::UserRole).value<void*>();
            if (ptr) {
                auto *gs = static_cast<GraphSignal*>(ptr);
                QColor color;
                if (gs->isBusLoad()) {
                    color = colors.statusWarning;
                } else if (item->data(0, Qt::UserRole + 3).isValid()) {
                    color = colors.channels[item->data(0, Qt::UserRole + 3).toInt() % channelCount];
                }
                if (color.isValid()) {
                    QPixmap pix(12, 12);
                    pix.fill(color);
                    item->setIcon(0, QIcon(pix));
                }
            }
        }
        ++it;
    }
}

void GraphWindow::applyThemeSignalColors()
{
    if (_visualizations.isEmpty())
        return;

    // Use the (already refreshed) tree swatches as the colour source, exactly
    // like onAddGraphClicked() does when signals are first added.
    QTreeWidgetItemIterator it(ui->signalTree);
    while (*it) {
        if ((*it)->checkState(0) == Qt::Checked) {
            auto *sig = static_cast<GraphSignal*>((*it)->data(0, Qt::UserRole).value<void*>());
            if (sig) {
                const QColor color = (*it)->icon(0).pixmap(1, 1).toImage().pixelColor(0, 0);
                for (VisualizationWidget *v : std::as_const(_visualizations)) {
                    if (v)
                        v->setSignalColor(sig, color);
                }
            }
        }
        ++it;
    }

    if (_exprTree) {
        for (int i = 0; i < _exprTree->topLevelItemCount(); ++i) {
            QTreeWidgetItem *item = _exprTree->topLevelItem(i);
            if (item->checkState(0) != Qt::Checked) continue;
            auto *sig = static_cast<GraphSignal*>(item->data(0, Qt::UserRole).value<void*>());
            if (!sig) continue;
            const QColor color = item->icon(0).pixmap(1, 1).toImage().pixelColor(0, 0);
            for (VisualizationWidget *v : std::as_const(_visualizations)) {
                if (v)
                    v->setSignalColor(sig, color);
            }
        }
    }
}

void GraphWindow::onSearchTextChanged(const QString &text)
{
    filterSignalTree(text);
}

void GraphWindow::filterSignalTree(const QString &searchText)
{
    QTreeWidgetItemIterator it(ui->signalTree);
    while (*it) {
        QTreeWidgetItem *item = *it;
        bool visible = shouldShowSignalItem(item, searchText);
        item->setHidden(!visible);

        if (visible) {
            QTreeWidgetItem *p = item->parent();
            while (p) {
                p->setHidden(false);
                if (!searchText.isEmpty()) {
                    p->setExpanded(true);
                }
                p = p->parent();
            }
        }
        ++it;
    }
}

bool GraphWindow::shouldShowSignalItem(QTreeWidgetItem *item, const QString &searchText)
{
    void* sigPtr = item->data(0, Qt::UserRole).value<void*>();
    if (sigPtr) {
        return searchText.isEmpty() || item->text(0).contains(searchText, Qt::CaseInsensitive);
    }

    for (int i = 0; i < item->childCount(); ++i) {
        if (shouldShowSignalItem(item->child(i), searchText)) {
            return true;
        }
    }

    if (!searchText.isEmpty() && item->text(0).contains(searchText, Qt::CaseInsensitive)) {
        return true;
    }
    return false;
}

void GraphWindow::onSignalItemChanged(QTreeWidgetItem *item, int column)
{
    if (column != 0) return;

    ui->signalTree->blockSignals(true);
    Qt::CheckState state = item->checkState(0);

    auto propagateDown = [&](auto self, QTreeWidgetItem *parentItem, Qt::CheckState checkState) -> void {
        for (int i = 0; i < parentItem->childCount(); ++i) {
            QTreeWidgetItem *child = parentItem->child(i);
            child->setCheckState(0, checkState);
            self(self, child, checkState);
        }
    };
    propagateDown(propagateDown, item, state);

    auto propagateUp = [&](auto self, QTreeWidgetItem *childItem) -> void {
        QTreeWidgetItem *parent = childItem->parent();
        if (!parent) return;

        int checkedCount = 0;
        int partiallyCheckedCount = 0;
        for (int i = 0; i < parent->childCount(); ++i) {
            Qt::CheckState childState = parent->child(i)->checkState(0);
            if (childState == Qt::Checked) checkedCount++;
            else if (childState == Qt::PartiallyChecked) partiallyCheckedCount++;
        }

        if (checkedCount == parent->childCount()) {
            parent->setCheckState(0, Qt::Checked);
        } else if (checkedCount > 0 || partiallyCheckedCount > 0) {
            parent->setCheckState(0, Qt::PartiallyChecked);
        } else {
            parent->setCheckState(0, Qt::Unchecked);
        }
        QFont font = parent->font(0);
        font.setBold(parent->checkState(0) != Qt::Unchecked);
        parent->setFont(0, font);

        self(self, parent);
    };

    QFont itemFont = item->font(0);
    itemFont.setBold(state != Qt::Unchecked);
    item->setFont(0, itemFont);
    propagateUp(propagateUp, item);
    ui->signalTree->blockSignals(false);
}

void GraphWindow::onAddGraphClicked()
{
    rebuildActiveSignals(true);
}

namespace {

bool parseCanIdHex(const QString &raw, bool extended, uint32_t &outId, QString &error)
{
    QString s = raw.trimmed();
    if (s.isEmpty())
    {
        error = QObject::tr("CAN ID is required (hex, e.g. 0x201)");
        return false;
    }
    if (s.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
        s = s.mid(2);
    bool ok = false;
    const uint32_t id = s.toUInt(&ok, 16);
    if (!ok)
    {
        error = QObject::tr("Invalid hex CAN ID '%1'").arg(raw.trimmed());
        return false;
    }
    const uint32_t maxId = extended ? 0x1FFFFFFFu : 0x7FFu;
    if (id > maxId)
    {
        error = extended ? QObject::tr("Extended CAN ID must be <= 0x1FFFFFFF")
                         : QObject::tr("Standard CAN ID must be <= 0x7FF (enable EFF for 29-bit)");
        return false;
    }
    outId = id;
    return true;
}

} // namespace

void GraphWindow::setupExpressionsTab()
{
    _exprTab = new QWidget(ui->tabWidget);
    auto *rootLayout = new QVBoxLayout(_exprTab);
    rootLayout->setContentsMargins(6, 6, 6, 6);
    rootLayout->setSpacing(6);

    auto *form = new QGridLayout();
    form->setHorizontalSpacing(6);
    form->setVerticalSpacing(4);

    _exprIdLabel = new QLabel(tr("CAN ID:"), _exprTab);
    _exprIdEdit = new QLineEdit(_exprTab);
    _exprIdEdit->setPlaceholderText(QStringLiteral("0x201"));
    _exprIdEdit->setMaximumWidth(68);
    _exprIdEdit->setMinimumWidth(48);
    _exprIdEdit->setFont(AppFonts::monoFont(9));

    _exprExtCheck = new QCheckBox(tr("EFF"), _exprTab);
    _exprExtCheck->setToolTip(tr("Extended 29-bit CAN ID"));

    _exprUnitLabel = new QLabel(tr("Unit:"), _exprTab);
    _exprUnitEdit = new QLineEdit(_exprTab);
    _exprUnitEdit->setMinimumWidth(44);
    _exprUnitEdit->setPlaceholderText(tr("rpm"));

    auto *row0 = new QHBoxLayout();
    row0->setContentsMargins(0, 0, 0, 0);
    row0->setSpacing(4);
    row0->addWidget(_exprIdEdit);
    row0->addWidget(_exprExtCheck);
    row0->addWidget(_exprUnitLabel);
    row0->addWidget(_exprUnitEdit, 1);

    form->addWidget(_exprIdLabel, 0, 0);
    form->addLayout(row0, 0, 1);

    _exprFormulaLabel = new QLabel(tr("Expr:"), _exprTab);
    _exprFormulaEdit = new QLineEdit(_exprTab);
    _exprFormulaEdit->setMinimumWidth(80);
    _exprFormulaEdit->setFont(AppFonts::monoFont(9));
    _exprFormulaEdit->setPlaceholderText(tr("e.g. f32(0) or i16be(2) * 0.1"));
    _exprFormulaEdit->setToolTip(tr("Supported: u8/i8/u16/i16/u32/i32/f32/f64 (le/be, bare defaults to le),\n"
                                    "b[i], bit(byte,bit), bits(start,len), sbits(start,len), dlc,\n"
                                    "+ - * / % & | ^ << >>, abs/min/max/clamp/rad2deg/deg2rad"));
    _exprHelper = new CanExpressionHelper(_exprFormulaEdit, _exprTab);

    auto *row1 = new QHBoxLayout();
    row1->setContentsMargins(0, 0, 0, 0);
    row1->setSpacing(4);
    row1->addWidget(_exprFormulaEdit, 1);
    row1->addWidget(_exprHelper->helpButton());

    form->addWidget(_exprFormulaLabel, 1, 0);
    form->addLayout(row1, 1, 1);
    form->addWidget(_exprHelper->quickBar(), 2, 0, 1, 2);

    _exprNameLabel = new QLabel(tr("Name:"), _exprTab);
    _exprNameEdit = new QLineEdit(_exprTab);
    _exprNameEdit->setMinimumWidth(60);
    _exprNameEdit->setPlaceholderText(tr("Optional display name"));
    _exprAddBtn = new QPushButton(tr("Add"), _exprTab);
    _exprCancelBtn = new QPushButton(tr("Cancel"), _exprTab);
    _exprCancelBtn->setVisible(false);

    auto *row2 = new QHBoxLayout();
    row2->setContentsMargins(0, 0, 0, 0);
    row2->setSpacing(4);
    row2->addWidget(_exprNameEdit, 1);
    row2->addWidget(_exprAddBtn);
    row2->addWidget(_exprCancelBtn);

    form->addWidget(_exprNameLabel, 3, 0);
    form->addLayout(row2, 3, 1);

    rootLayout->addLayout(form);

    _exprErrorLabel = new QLabel(_exprTab);
    _exprErrorLabel->setWordWrap(true);
    _exprErrorLabel->setVisible(false);
    updateExpressionErrorTheme();
    rootLayout->addWidget(_exprErrorLabel);

    _exprTree = new QTreeWidget(_exprTab);
    _exprTree->setRootIsDecorated(false);
    _exprTree->setAlternatingRowColors(true);
    _exprTree->setHeaderLabels({tr("Name"), tr("CAN ID"), tr("Expression"), tr("Value")});
    _exprTree->header()->setStretchLastSection(true);
    _exprTree->setColumnWidth(0, 110);
    _exprTree->setColumnWidth(1, 70);
    _exprTree->setColumnWidth(2, 120);
    rootLayout->addWidget(_exprTree, 1);

    auto *btnRow = new QHBoxLayout();
    _exprEditBtn = new QPushButton(tr("Edit"), _exprTab);
    _exprRemoveBtn = new QPushButton(tr("Remove"), _exprTab);
    btnRow->addWidget(_exprEditBtn);
    btnRow->addWidget(_exprRemoveBtn);
    btnRow->addStretch(1);
    rootLayout->addLayout(btnRow);

    ui->tabWidget->addTab(_exprTab, tr("Expressions"));
    ui->tabWidget->setCurrentWidget(_exprTab);

    connect(_exprIdEdit, &QLineEdit::textChanged, this, &GraphWindow::onExprInputChanged);
    connect(_exprExtCheck, &QCheckBox::toggled, this, &GraphWindow::onExprInputChanged);
    connect(_exprFormulaEdit, &QLineEdit::textChanged, this, &GraphWindow::onExprInputChanged);
    connect(_exprFormulaEdit, &QLineEdit::returnPressed, this, &GraphWindow::onAddOrUpdateExpression);
    connect(_exprNameEdit, &QLineEdit::returnPressed, this, &GraphWindow::onAddOrUpdateExpression);
    connect(_exprAddBtn, &QPushButton::clicked, this, &GraphWindow::onAddOrUpdateExpression);
    connect(_exprCancelBtn, &QPushButton::clicked, this, &GraphWindow::onCancelEditExpression);
    connect(_exprEditBtn, &QPushButton::clicked, this, &GraphWindow::onEditSelectedExpression);
    connect(_exprRemoveBtn, &QPushButton::clicked, this, &GraphWindow::onRemoveSelectedExpression);
    connect(_exprTree, &QTreeWidget::itemChanged, this, &GraphWindow::onExpressionItemChanged);
    connect(_exprTree, &QTreeWidget::itemDoubleClicked, this, &GraphWindow::onExpressionItemDoubleClicked);

    auto *delShortcut = new QShortcut(QKeySequence::Delete, _exprTree);
    delShortcut->setContext(Qt::WidgetShortcut);
    connect(delShortcut, &QShortcut::activated, this, &GraphWindow::onRemoveSelectedExpression);
}

void GraphWindow::updateExpressionErrorTheme()
{
    if (!_exprErrorLabel) return;
    const QColor errColor = ThemeManager::instance().colors().statusError;
    _exprErrorLabel->setStyleSheet(QStringLiteral("color: %1;").arg(errColor.name()));
}

void GraphWindow::addExpressionRow(GraphSignal *sig, bool checked, const QColor &explicitColor, int channelIdx)
{
    auto *item = new QTreeWidgetItem(_exprTree);
    const int hexWidth = sig->expressionIsExtended() ? 8 : 3;
    const QString idText = QStringLiteral("0x%1")
        .arg(QString::number(sig->expressionCanId(), 16).toUpper().rightJustified(hexWidth, QLatin1Char('0')));

    item->setText(0, sig->name());
    item->setText(1, idText);
    item->setText(2, sig->expressionSource());
    item->setText(3, QStringLiteral("—"));
    item->setFont(1, AppFonts::monoFont(9));
    item->setFont(2, AppFonts::monoFont(9));
    item->setFont(3, AppFonts::monoFont(9));
    item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
    item->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);

    item->setData(0, Qt::UserRole, QVariant::fromValue(static_cast<void*>(sig)));
    item->setData(0, Qt::UserRole + 3, channelIdx);
    const QString customName = (sig->name() == QStringLiteral("%1: %2").arg(idText, sig->expressionSource()))
                                   ? QString()
                                   : sig->name();
    item->setData(0, Qt::UserRole + 5, customName);

    const auto &channels = ThemeManager::instance().colors().channels;
    QColor swatch = explicitColor.isValid()
                        ? explicitColor
                        : channels[channelIdx % std::max<int>(1, static_cast<int>(channels.size()))];
    if (explicitColor.isValid())
        item->setData(0, Qt::UserRole + 4, explicitColor);

    QPixmap pix(12, 12);
    pix.fill(swatch);
    item->setIcon(0, QIcon(pix));
}

void GraphWindow::refreshExpressionIcons()
{
    if (!_exprTree) return;
    const auto &channels = ThemeManager::instance().colors().channels;
    const int channelCount = static_cast<int>(channels.size());
    if (channelCount <= 0) return;

    for (int i = 0; i < _exprTree->topLevelItemCount(); ++i)
    {
        QTreeWidgetItem *item = _exprTree->topLevelItem(i);
        if (item->data(0, Qt::UserRole + 4).isValid())
            continue;
        const int chIdx = item->data(0, Qt::UserRole + 3).toInt();
        QPixmap pix(12, 12);
        pix.fill(channels[chIdx % channelCount]);
        item->setIcon(0, QIcon(pix));
    }
}

void GraphWindow::onExprInputChanged()
{
    if (!_exprErrorLabel) return;
    const QString formula = _exprFormulaEdit->text().trimmed();
    if (formula.isEmpty())
    {
        _exprErrorLabel->clear();
        _exprErrorLabel->setVisible(false);
        return;
    }
    const auto compiled = CanExpression::compile(formula);
    if (!compiled.ok())
    {
        _exprErrorLabel->setText(compiled.error);
        _exprErrorLabel->setVisible(true);
        return;
    }
    uint32_t id = 0;
    QString idErr;
    if (!_exprIdEdit->text().trimmed().isEmpty() && !parseCanIdHex(_exprIdEdit->text(), _exprExtCheck->isChecked(), id, idErr))
    {
        _exprErrorLabel->setText(idErr);
        _exprErrorLabel->setVisible(true);
        return;
    }
    _exprErrorLabel->clear();
    _exprErrorLabel->setVisible(false);
}

void GraphWindow::onAddOrUpdateExpression()
{
    uint32_t canId = 0;
    QString idErr;
    if (!parseCanIdHex(_exprIdEdit->text(), _exprExtCheck->isChecked(), canId, idErr))
    {
        _exprErrorLabel->setText(idErr);
        _exprErrorLabel->setVisible(true);
        _exprIdEdit->setFocus();
        return;
    }

    const QString formula = _exprFormulaEdit->text().trimmed();
    const auto compiled = CanExpression::compile(formula);
    if (!compiled.ok())
    {
        _exprErrorLabel->setText(compiled.error);
        _exprErrorLabel->setVisible(true);
        _exprFormulaEdit->setFocus();
        return;
    }

    _exprErrorLabel->clear();
    _exprErrorLabel->setVisible(false);

    const bool isExt = _exprExtCheck->isChecked();
    const QString customName = _exprNameEdit->text().trimmed();
    const QString unit = _exprUnitEdit->text().trimmed();

    auto *newSig = new GraphSignal(canId, isExt, customName, unit, compiled.expr);

    if (_editingExprSignal)
    {
        // Replace existing row safely after draining the background worker.
        QMetaObject::invokeMethod(_decoderWorker, "clearActiveSignals", Qt::BlockingQueuedConnection);
        for (auto v : _visualizations) v->clearSignals();

        QTreeWidgetItem *targetItem = nullptr;
        for (int i = 0; i < _exprTree->topLevelItemCount(); ++i)
        {
            QTreeWidgetItem *item = _exprTree->topLevelItem(i);
            if (static_cast<GraphSignal*>(item->data(0, Qt::UserRole).value<void*>()) == _editingExprSignal)
            {
                targetItem = item;
                break;
            }
        }

        const int oldIdx = _expressionSignals.indexOf(_editingExprSignal);
        if (oldIdx >= 0)
            _expressionSignals[oldIdx] = newSig;
        else
            _expressionSignals.append(newSig);
        delete _editingExprSignal;
        _editingExprSignal = nullptr;

        if (targetItem)
        {
            _exprTree->blockSignals(true);
            const int hexWidth = isExt ? 8 : 3;
            const QString idText = QStringLiteral("0x%1")
                .arg(QString::number(canId, 16).toUpper().rightJustified(hexWidth, QLatin1Char('0')));
            targetItem->setText(0, newSig->name());
            targetItem->setText(1, idText);
            targetItem->setText(2, newSig->expressionSource());
            targetItem->setText(3, QStringLiteral("—"));
            targetItem->setData(0, Qt::UserRole, QVariant::fromValue(static_cast<void*>(newSig)));
            targetItem->setData(0, Qt::UserRole + 5, customName);
            _exprTree->blockSignals(false);
        }
        onCancelEditExpression();
    }
    else
    {
        _expressionSignals.append(newSig);
        const int chIdx = static_cast<int>(_expressionSignals.size() - 1);
        _exprTree->blockSignals(true);
        addExpressionRow(newSig, true, QColor(), chIdx);
        _exprTree->blockSignals(false);

        _exprFormulaEdit->clear();
        _exprNameEdit->clear();
        _exprFormulaEdit->setFocus();
    }

    rebuildActiveSignals(true);
}

void GraphWindow::onCancelEditExpression()
{
    _editingExprSignal = nullptr;
    _exprAddBtn->setText(tr("Add"));
    _exprCancelBtn->setVisible(false);
    _exprFormulaEdit->clear();
    _exprNameEdit->clear();
    _exprUnitEdit->clear();
    _exprErrorLabel->clear();
    _exprErrorLabel->setVisible(false);
}

void GraphWindow::onEditSelectedExpression()
{
    if (!_exprTree) return;
    QTreeWidgetItem *item = _exprTree->currentItem();
    if (!item) return;
    onExpressionItemDoubleClicked(item, 0);
}

void GraphWindow::onExpressionItemDoubleClicked(QTreeWidgetItem *item, int /*column*/)
{
    if (!item) return;
    auto *sig = static_cast<GraphSignal*>(item->data(0, Qt::UserRole).value<void*>());
    if (!sig || !sig->isExpression()) return;

    _editingExprSignal = sig;
    const int hexWidth = sig->expressionIsExtended() ? 8 : 3;
    _exprIdEdit->setText(QStringLiteral("0x%1")
        .arg(QString::number(sig->expressionCanId(), 16).toUpper().rightJustified(hexWidth, QLatin1Char('0'))));
    _exprExtCheck->setChecked(sig->expressionIsExtended());
    _exprUnitEdit->setText(sig->unit());
    _exprFormulaEdit->setText(sig->expressionSource());
    _exprNameEdit->setText(item->data(0, Qt::UserRole + 5).toString());
    _exprAddBtn->setText(tr("Update"));
    _exprCancelBtn->setVisible(true);
    _exprFormulaEdit->setFocus();
    _exprFormulaEdit->selectAll();
}

void GraphWindow::onRemoveSelectedExpression()
{
    if (!_exprTree) return;
    QTreeWidgetItem *item = _exprTree->currentItem();
    if (!item) return;

    auto *sig = static_cast<GraphSignal*>(item->data(0, Qt::UserRole).value<void*>());
    if (sig == _editingExprSignal)
        onCancelEditExpression();

    QMetaObject::invokeMethod(_decoderWorker, "clearActiveSignals", Qt::BlockingQueuedConnection);
    for (auto v : _visualizations) v->clearSignals();

    delete item;
    if (sig)
    {
        _expressionSignals.removeOne(sig);
        delete sig;
    }

    rebuildActiveSignals(false);
}

void GraphWindow::onExpressionItemChanged(QTreeWidgetItem *item, int column)
{
    if (!item || column != 0) return;
    rebuildActiveSignals(true);
}

void GraphWindow::rebuildActiveSignals(bool rewindWindow)
{
    if (_visualizations.isEmpty()) return;

    for (auto v : _visualizations)
        v->clearSignals();

    QTreeWidgetItemIterator it(ui->signalTree);
    while (*it)
    {
        if ((*it)->checkState(0) == Qt::Checked)
        {
            void *sigPtr = (*it)->data(0, Qt::UserRole).value<void*>();
            if (sigPtr)
            {
                auto *sig = static_cast<GraphSignal*>(sigPtr);
                BusInterfaceIdList interfaces = (*it)->data(0, Qt::UserRole + 1).value<BusInterfaceIdList>();
                QColor sigColor = (*it)->icon(0).pixmap(1, 1).toImage().pixelColor(0, 0);
                for (auto v : _visualizations)
                {
                    v->addSignal(sig, interfaces);
                    v->setSignalColor(sig, sigColor);
                }
            }
        }
        ++it;
    }

    if (_exprTree)
    {
        for (int i = 0; i < _exprTree->topLevelItemCount(); ++i)
        {
            QTreeWidgetItem *item = _exprTree->topLevelItem(i);
            if (item->checkState(0) != Qt::Checked) continue;
            auto *sig = static_cast<GraphSignal*>(item->data(0, Qt::UserRole).value<void*>());
            if (!sig) continue;
            QColor sigColor = item->icon(0).pixmap(1, 1).toImage().pixelColor(0, 0);
            for (auto v : _visualizations)
            {
                v->addSignal(sig, BusInterfaceIdList{});
                v->setSignalColor(sig, sigColor);
            }
        }
    }

    if (rewindWindow)
    {
        _sessionStartTime = -1.0;
    }
    notifyWorkerActiveSignals();
    if (rewindWindow)
    {
        int windowSeconds = _activeVisualization ? _activeVisualization->getWindowDuration() : 0;
        emit requestDecoderRewindForWindow(windowSeconds);
    }
}

void GraphWindow::updateExpressionLiveValues(const QMap<GraphSignal*, DecodedSignalData> &newPoints)
{
    if (!_exprTree || newPoints.isEmpty()) return;
    for (int i = 0; i < _exprTree->topLevelItemCount(); ++i)
    {
        QTreeWidgetItem *item = _exprTree->topLevelItem(i);
        auto *sig = static_cast<GraphSignal*>(item->data(0, Qt::UserRole).value<void*>());
        if (!sig) continue;
        const auto it = newPoints.constFind(sig);
        if (it == newPoints.constEnd() || it->values.isEmpty()) continue;
        const double latest = it->values.last();
        const QString numStr = QString::number(latest, 'g', 6);
        const QString u = sig->unit();
        item->setText(3, u.isEmpty() ? numStr : QStringLiteral("%1 %2").arg(numStr, u));
    }
}
