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

#pragma once

#include <QElapsedTimer>
#include <QTimer>

#include "core/Backend.h"
#include "core/ConfigurableWidget.h"
#include "core/MeasurementSetup.h"
#include "db/model/CanDbSignal.h"
#include "GraphSignal.h"
#include "VisualizationWidget.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class CanExpressionHelper;

namespace Ui {
class GraphWindow;
}

class QDomDocument;
class QDomElement;

struct DecodedSignalData;

class SignalDecoderWorker : public QObject
{
    Q_OBJECT
public:
    explicit SignalDecoderWorker(Backend& backend, QObject *parent = nullptr);

public slots:
    void updateActiveSignals(const QList<GraphSignal*>& activeSignals, const QMap<GraphSignal*, BusInterfaceIdList>& signalInterfaces, double globalStartTime);
    void clearActiveSignals();
    void reset();
    void rewindForWindow(int windowSeconds);
    void onTraceAppended();
    void onTraceCleared();
    void setMeasurementActive(bool active);

private slots:
    void onDecayTick();

signals:
    void dataDecoded(const QMap<GraphSignal*, DecodedSignalData>& newPoints, double globalStartTime);

private:
    struct BusLoadEntry { double timestamp; uint32_t bits; };

    // Sliding window over the last second of traffic. The window is kept as a
    // QList plus a head index (QList::removeFirst() is a memmove, which made
    // pruning quadratic) and the bit count is maintained incrementally instead
    // of re-summing the whole window for every single frame.
    struct BusLoadState
    {
        QList<BusLoadEntry> window;
        int head = 0;
        uint64_t bitsInWindow = 0;
        double lastEmit = -1.0;
    };

    void decodeMessagesLocked(const QVector<BusMessage> &messages);
    void sampleBusLoad(GraphSignal *signal, BusLoadState &state, double t,
                       QMap<GraphSignal*, DecodedSignalData> &newPoints);
    void updateDecayTimer();

    Backend& _backend;
    uint64_t _nextSeq = 0;
    uint64_t _traceGeneration = 0;
    uint64_t _pendingDroppedWarn = 0;
    QElapsedTimer _lastDropWarnTimer;
    double _globalStartTime;
    bool _measurementActive = true;
    double _traceTimeAnchor = -1.0;
    QElapsedTimer _sinceTraceTimeAnchor;
    QTimer* _decayTimer = nullptr;
    QList<GraphSignal*> _activeSignals;
    QMap<GraphSignal*, BusInterfaceIdList> _signalInterfaces;
    QMap<GraphSignal*, BusLoadState> _busLoadStates;
    QMutex _mutex;
};

class GraphWindow : public ConfigurableWidget
{
    Q_OBJECT

public:
    explicit GraphWindow(QWidget *parent, Backend &backend);
    ~GraphWindow();
    virtual bool saveXML(Backend &backend, QDomDocument &xml, QDomElement &root);
    virtual bool loadXML(Backend &backend, QDomElement &el);

protected:
    void retranslateUi() override;
    void showEvent(QShowEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private slots:
    void onViewTypeChanged(int index);
    void onClearClicked();
    void onDurationChanged(int index);
    void onZoomInClicked();
    void onZoomOutClicked();
    void on_resetZoomButton_clicked();
    void onDecodedDataReady(const QMap<GraphSignal*, DecodedSignalData>& newPoints, double globalStartTime);
    void onMouseMove(QMouseEvent *event);
    void onLegendMarkerClicked();
    void onColumnSelectorChanged(int val);
    void onFullResetClicked();
    void populateSignalTree();

    void onSearchTextChanged(const QString &text);
    void onSignalItemChanged(class QTreeWidgetItem *item, int column);
    void onAddGraphClicked();

    void onExprInputChanged();
    void onAddOrUpdateExpression();
    void onCancelEditExpression();
    void onEditSelectedExpression();
    void onRemoveSelectedExpression();
    void onExpressionItemChanged(QTreeWidgetItem *item, int column);
    void onExpressionItemDoubleClicked(QTreeWidgetItem *item, int column);

    void onResumeMeasurement();
    void onPauseMeasurement();
    void onCursorsToggled(bool enabled);
    void onCursorsUpdated(const QString &summary);
    void onTriggerFired(const QString &reason, double timestampSec);
    void onAutoScrollChanged(bool active);
    void onPanelToggleClicked(bool visible);

signals:
    void activeSignalsUpdated(const QList<GraphSignal*>& activeSignals, const QMap<GraphSignal*, BusInterfaceIdList>& signalInterfaces, double globalStartTime);
    void requestDecoderReset();
    void requestDecoderRewindForWindow(int windowSeconds);
    void measurementActiveChanged(bool active);

private:
    void connectLegendMarkers(VisualizationWidget* v);
    Ui::GraphWindow *ui;
    QComboBox *_columnSelector = nullptr;
    QLabel *_columnLabel = nullptr;
    QWidget *_columnContainer = nullptr;
    QLabel *_cursorBarLabel = nullptr;
    QPushButton *_panelToggleBtn = nullptr;
    Backend &_backend;
    double _sessionStartTime = -1.0;
    QList<VisualizationWidget*> _visualizations;
    VisualizationWidget* _activeVisualization;
    bool _measurementActive = true;
    bool _autoScrollActive = true;
    bool _splitterInitialized = false;
    int _pendingXmlTabWidth = -1;

    QList<GraphSignal*> _ownedSignals;
    QList<GraphSignal*> _expressionSignals;

    // Expressions / Watch tab widgets (built in setupExpressionsTab)
    QWidget *_exprTab = nullptr;
    QLabel *_exprIdLabel = nullptr;
    QLineEdit *_exprIdEdit = nullptr;
    QCheckBox *_exprExtCheck = nullptr;
    QLabel *_exprUnitLabel = nullptr;
    QLineEdit *_exprUnitEdit = nullptr;
    QLabel *_exprFormulaLabel = nullptr;
    QLineEdit *_exprFormulaEdit = nullptr;
    CanExpressionHelper *_exprHelper = nullptr;
    QLabel *_exprNameLabel = nullptr;
    QLineEdit *_exprNameEdit = nullptr;
    QPushButton *_exprAddBtn = nullptr;
    QPushButton *_exprCancelBtn = nullptr;
    QLabel *_exprErrorLabel = nullptr;
    QTreeWidget *_exprTree = nullptr;
    QPushButton *_exprEditBtn = nullptr;
    QPushButton *_exprRemoveBtn = nullptr;
    GraphSignal *_editingExprSignal = nullptr;

    void setupVisualizations();
    void setupExpressionsTab();
    void rebuildActiveSignals(bool rewindWindow);
    void updateExpressionLiveValues(const QMap<GraphSignal*, DecodedSignalData> &newPoints);
    void refreshExpressionIcons();
    void addExpressionRow(GraphSignal *sig, bool checked, const QColor &explicitColor, int channelIdx);
    void updateExpressionErrorTheme();
    void updateAutoScrollButtonStyle();
    void applyInitialSplitterSizes(int preferredTabWidth = -1);
    void updateVisualizationActivation();
    void clearGraphData();
    void resetGraphView();
    void notifyWorkerActiveSignals();

    void filterSignalTree(const QString &searchText);
    bool shouldShowSignalItem(class QTreeWidgetItem *item, const QString &searchText);

    // Runtime theme switches: QChart::setTheme() resets explicit series colours,
    // so the signal-tree swatches and the series colours are refreshed together
    // (without rebuilding the tree, which would lose the check state).
    void refreshSignalTreeIcons();
    void applyThemeSignalColors();

    void applyPendingSignals();

    struct PendingSignal {
        QString type;   // "can", "lin", "busload"
        QString parent; // message/frame name, or "" for busload
        QString name;   // signal name or full bus-load label
        QColor  color;
    };
    QList<PendingSignal> _pendingSignals;

    QThread* _decoderThread = nullptr;
    SignalDecoderWorker* _decoderWorker = nullptr;
};
