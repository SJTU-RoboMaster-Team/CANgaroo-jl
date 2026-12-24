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
#include "mainwindow.h"
#include "ui_mainwindow.h"

#include <QtWidgets>
#include <QMdiArea>
#include <QCloseEvent>
#include <QTimer>
#include <QLabel>
#include <QRegularExpression>
#include <QDockWidget>
#include <QStatusBar>
#include <QDomDocument>
#include <QPalette>
#include <QStyleHints>
#include <QPainter>
#include <QSvgRenderer>
#include <QActionGroup>
#include <QEvent>
#include <QFileInfo>
#include <QToolButton>
#include <QDesktopServices>
#include <QStandardPaths>
#include <QUrl>

#include "core/MeasurementSetup.h"
#include "core/MeasurementNetwork.h"
#include "core/MeasurementInterface.h"
#include "core/Backend.h"
#include "core/BusTrace.h"
#include "core/ThemeManager.h"
#include "core/TraceFileReader.h"
#include "core/TraceRecorder.h"
#include "core/TriggerCaptureManager.h"
#include "core/UpdateChecker.h"
#include "window/TraceWindow/TraceWindow.h"
#include "window/SetupDialog/SetupDialog.h"
#include "window/LogWindow/LogWindow.h"
#include "window/GraphWindow/GraphWindow.h"
#include "window/CanStatusWindow/CanStatusWindow.h"
#include "window/RawTxWindow/RawTxWindow.h"
#include "window/TxGeneratorWindow/TxGeneratorWindow.h"
#include "window/ReplayWindow/ReplayWindow.h"
#include "window/SettingsDialog/SettingsDialog.h"
#include "window/RecordingDialog/RecordingDialog.h"
#include "window/TriggerCaptureDialog/TriggerCaptureDialog.h"
#include "window/HardwareDialog/HardwareDialog.h"
#include "window/HelpDialog/HelpDialog.h"
#include "window/MotorView/MotorView.h"
#include "helpers/apphelpers.h"
#include "helpers/translation.h"

#include "driver/CandleApiDriver/CandleApiDriver.h"


MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent),
                                          ui(new Ui::MainWindow)
{
    ui->setupUi(this);

    initVersion();
    initActions();
    initDrivers();
    initGeometry();
    initWorkspace();
    initAppearance();
}

MainWindow::~MainWindow()
{
    delete ui;
}

void MainWindow::initVersion()
{
    QCoreApplication::setApplicationVersion(VERSION_STRING);

    const QString version = QCoreApplication::applicationVersion();
    setWindowTitle(baseWindowTitle());

    auto *versionLabel = new QLabel(this);
    versionLabel->setObjectName(QStringLiteral("versionLabel"));
    versionLabel->setText(QStringLiteral("v%1").arg(version));
    versionLabel->setToolTip(QStringLiteral("CANgaroo v%1").arg(version));
    versionLabel->setStyleSheet("padding-right: 15px; font-weight: bold; font-size: 12px;");
    statusBar()->addPermanentWidget(versionLabel);

    setWindowIcon(QIcon(":/assets/cangaroo.png"));
}

QString MainWindow::baseWindowTitle() const
{
    return tr("CANgaroo") + QStringLiteral(" v%1").arg(QCoreApplication::applicationVersion());
}

void MainWindow::initActions()
{
    connect(ui->action_Trace_View, &QAction::triggered, this, [this]() { createTraceWindow(); });
    connect(ui->actionLog_View, &QAction::triggered, this, [this]() { addLogWidget(); });
    connect(ui->actionGraph_View, &QAction::triggered, this, [this]() { createGraphWindow(); });
    connect(ui->actionGraph_View_2, &QAction::triggered, this, [this]() { addGraphWidget(); });
    connect(ui->actionSetup, &QAction::triggered, this, &MainWindow::showSetupDialog);
    connect(ui->actionTransmit_View, &QAction::triggered, this, [this]() { addRawTxWidget(); });
    connect(ui->actionGenerator_View, &QAction::triggered, this, [this]() { addTxGeneratorWidget(); });
    connect(ui->actionReplay_View, &QAction::triggered, this, [this]() { addReplayWidget(); });
    connect(ui->actionSettings, &QAction::triggered, this, &MainWindow::showSettingsDialog);

    auto *actionStandaloneGraph = new QAction(tr("Standalone Graph"), this);
    actionStandaloneGraph->setShortcut(QKeySequence("Ctrl+Shift+B"));
    ui->menuWindow->addAction(actionStandaloneGraph);
    connect(actionStandaloneGraph, &QAction::triggered, this, &MainWindow::createStandaloneGraphWindow);
    _actionStandaloneGraph = actionStandaloneGraph;

    auto *actionMotorView = new QAction(tr("Motor View"), this);
    actionMotorView->setShortcut(QKeySequence("Ctrl+Shift+M"));
    ui->menu_New->addAction(actionMotorView);
    connect(actionMotorView, &QAction::triggered, this, [this]() { addMotorWidget(); });
    _actionMotorView = actionMotorView;

    auto *actionCloseTab = new QAction(tr("Close Tab"), this);
    actionCloseTab->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_W));
    ui->menuWindow->addAction(actionCloseTab);
    connect(actionCloseTab, &QAction::triggered, this,
            [this]() { closeTab(ui->mainTabs->currentIndex()); });
    _actionCloseTab = actionCloseTab;

    // Tabs are only closable while more than one tab exists (see createTab()).
    connect(ui->mainTabs, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTab);

    connect(ui->actionStart_Measurement, &QAction::triggered, this, &MainWindow::startMeasurement);
    connect(ui->btnStartMeasurement, &QPushButton::released, this, &MainWindow::startMeasurement);
    connect(ui->actionStop_Measurement, &QAction::triggered, this, &MainWindow::stopMeasurement);
    connect(ui->btnStopMeasurement, &QPushButton::released, this, &MainWindow::stopMeasurement);
    connect(ui->btnSetupMeasurement, &QPushButton::released, this, &MainWindow::showSetupDialog);

    connect(ui->actionReload_Interfaces, &QAction::triggered, this, &MainWindow::reloadInterfaces);
    connect(ui->actionHardware, &QAction::triggered, this, &MainWindow::showHardwareDialog);

    connect(&backend(), &Backend::beginMeasurement, this, &MainWindow::updateMeasurementActions);
    connect(&backend(), &Backend::endMeasurement, this, &MainWindow::updateMeasurementActions);
    updateMeasurementActions();

    connect(ui->actionUser_Guide, &QAction::triggered, this, &MainWindow::showUserGuide);
    connect(ui->actionCheck_for_Updates, &QAction::triggered, this, &MainWindow::checkForUpdates);
    connect(ui->actionAbout, &QAction::triggered, this, &MainWindow::showAboutDialog);

    auto *actionExportFull = new QAction(tr("&Export Trace Buffer..."), this);
    actionExportFull->setToolTip(tr("Save a snapshot of the current in-memory Trace buffer to a file"));
    connect(actionExportFull, &QAction::triggered, this, &MainWindow::exportFullTrace);
    ui->menu_Trace->addAction(actionExportFull);
    _actionExportFull = actionExportFull;

    auto *actionImportFull = new QAction(tr("&Import Trace File..."), this);
    actionImportFull->setToolTip(tr("Load a saved CAN/FD trace file into the Trace view"));
    connect(actionImportFull, &QAction::triggered, this, &MainWindow::importFullTrace);
    ui->menu_Trace->addAction(actionImportFull);
    _actionImportFull = actionImportFull;

    // Build "Open Recent" submenu and insert it before "Save Workspace..." in menuFile.
    m_recentFilesMenu = new QMenu(tr("Open Recent"), this);
    ui->menuFile->insertMenu(ui->action_WorkspaceSave, m_recentFilesMenu);
    ui->menuFile->insertSeparator(ui->action_WorkspaceSave);
    updateRecentFilesMenu();

    // Open Standalone Graph Button
    // The icon is set in applyActionIcons() so it tracks the palette.
    _btnOpenGraph = new QPushButton(tr("Graph"), this);
    _btnOpenGraph->setToolTip(tr("Open Standalone Graph Window (Ctrl+Shift+B)"));
    _btnOpenGraph->setCursor(Qt::PointingHandCursor);
    ui->horizontalLayoutControls->insertWidget(4, _btnOpenGraph);
    connect(_btnOpenGraph, &QPushButton::clicked, this, &MainWindow::createStandaloneGraphWindow);

    initRecording();
    initTriggerCapture();
    initDisconnectBanner();
}

void MainWindow::initDrivers()
{
    // addCanDriver takes ownership via the reference; the raw pointer is intentionally discarded.
    Backend::instance().addCanDriver(*(new CandleApiDriver(Backend::instance())));
}

void MainWindow::initGeometry()
{
    const bool restoreEnabled = settings.value("ui/restoreWindowGeometry", false).toBool();
    ui->actionRestore_Window->setChecked(restoreEnabled);

    if (!restoreEnabled)
        return;

    if (!restoreGeometry(settings.value("mainWindow/geometry").toByteArray()))
    {
        resize(1365, 900);
        if (QScreen *screen = QGuiApplication::primaryScreen())
            move(screen->availableGeometry().center() - rect().center());
        settings.setValue("mainWindow/maximized", false);
    }
    restoreState(settings.value("mainWindow/state").toByteArray());
}

void MainWindow::initWorkspace()
{
    setWorkspaceModified(false);
    newWorkspace();

    // Restore each tab's inner dock layout after newWorkspace() creates them.
    // Must be deferred via singleShot(0) so it fires after the resizeDocks()
    // timer registered inside createTraceWindow() — both use timeout 0,
    // Qt processes them FIFO, so this restore always wins.
    if (settings.value("ui/restoreWindowGeometry", false).toBool())
    {
        for (int i = 0; i < ui->mainTabs->count(); i++)
        {
            QMainWindow *tab = qobject_cast<QMainWindow *>(ui->mainTabs->widget(i));
            if (!tab)
                continue;
            const QByteArray tabState = settings.value(QString("mainWindow/tab_%1_state").arg(i)).toByteArray();
            if (!tabState.isEmpty())
                QTimer::singleShot(0, tab, [tab, tabState]() { tab->restoreState(tabState); });
        }
    }

    // Must be called after drivers/plugins are initialized.
    _setupDlg = new SetupDialog(Backend::instance(), this);
}

void MainWindow::initAppearance()
{
    // The translator is installed in main() before this window is constructed,
    // so all constructor-time texts already use the saved language.
    createLanguageMenu();

    // Theme mode: light (default), dark, or follow the system. Older profiles
    // stored a QStyle name / "native styling" flag instead; P1 migrates them
    // to the bundled Claude-like light theme.
    if (!settings.contains(QStringLiteral("ui/themeMode")))
        settings.setValue(QStringLiteral("ui/themeMode"), QStringLiteral("light"));

    applyCurrentTheme();

    // Follow live light/dark switches of the desktop when the user chose the
    // "follow system" mode.
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged,
            this, [this](Qt::ColorScheme) { applyCurrentTheme(); });
#endif

    // Load saved font size.
    const int savedFontSize = settings.value("ui/fontSize", 6).toInt();
    if (savedFontSize > 6)
        applyFontSize(savedFontSize);

    // Load saved trace size limit.
    backend().getTrace()->setMaxSize(settings.value("trace/maxSize", 50000).toInt());
}

void MainWindow::applyCurrentTheme()
{
    const QString mode = settings.value(QStringLiteral("ui/themeMode"), QStringLiteral("light")).toString();

    ThemeManager::Theme theme = ThemeManager::Light;
    if (mode == QLatin1String("dark"))
    {
        theme = ThemeManager::Dark;
    }
    else if (mode == QLatin1String("system"))
    {
        bool systemDark = false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        systemDark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#else
        const QPalette defaultPalette;
        systemDark = defaultPalette.color(QPalette::WindowText).lightness()
                     > defaultPalette.color(QPalette::Window).lightness();
#endif
        theme = systemDark ? ThemeManager::Dark : ThemeManager::Light;
    }

    ThemeManager::instance().applyTheme(theme);

    applyTabBackgrounds();
    applyActionIcons();
    applyDisconnectBannerTheme();
}

void MainWindow::applyTabBackgrounds()
{
    // The tab pages get a subtle background derived from the active palette so
    // they read as a distinct canvas without ever becoming a hard-coded light
    // patch in a dark theme. Start from QApplication::palette() so theme
    // switches never preserve stale text/base colors on tab children.
    const QColor bg = tabBackgroundColor();
    for (int i = 0; i < ui->mainTabs->count(); ++i)
    {
        QWidget *page = ui->mainTabs->widget(i);
        if (!page)
            continue;
        QPalette pal(QApplication::palette());
        pal.setColor(QPalette::Window, bg);
        page->setAutoFillBackground(true);
        page->setPalette(pal);
    }
}

QColor MainWindow::tabBackgroundColor() const
{
    return ThemeManager::instance().colors().tabBackground;
}

QIcon MainWindow::symbolicIcon(const QString &name) const
{
    // Render a bundled Adwaita symbolic SVG recolored to the current text color.
    // This is independent of the SVG's own fill, and guarantees visible icons in
    // both light and dark themes — and inside the AppImage, where no desktop
    // icon theme is available to QIcon::fromTheme.
    return AppHelpers::recoloredSvgIcon(QStringLiteral(":/assets/icons/%1-symbolic.svg").arg(name),
                                        QApplication::palette().color(QPalette::WindowText));
}

void MainWindow::applyActionIcons()
{
    // Prefer the desktop's icon theme (freedesktop names) so a native install
    // matches the rest of the system; fall back to a bundled, palette-recolored
    // symbolic icon so menus/toolbars still have icons inside the AppImage.
    const auto setIcon = [this](QAction *action, const QString &name)
    {
        if (action)
            action->setIcon(QIcon::fromTheme(name, symbolicIcon(name)));
    };

    setIcon(ui->action_WorkspaceNew,      "document-new");
    setIcon(ui->action_WorkspaceOpen,     "document-open");
    setIcon(ui->action_WorkspaceSave,     "document-save");
    setIcon(ui->action_WorkspaceSaveAs,   "document-save-as");
    setIcon(ui->action_Quit,              "application-exit");
    setIcon(ui->actionSettings,           "preferences-system");
    setIcon(ui->actionStart_Measurement,  "media-playback-start");
    setIcon(ui->actionStop_Measurement,   "media-playback-stop");
    setIcon(ui->actionReload_Interfaces,  "view-refresh");
    setIcon(ui->actionHardware,           "drive-harddisk-usb");
    setIcon(ui->actionSetup,              "preferences-other");
    setIcon(ui->actionUser_Guide,         "help-about");
    setIcon(ui->actionAbout,              "help-about");
    setIcon(ui->action_TraceClear,        "edit-clear");
    setIcon(_actionExportFull,            "document-save");
    setIcon(_actionImportFull,            "document-open");

    if (ui->actionCheck_for_Updates)
        ui->actionCheck_for_Updates->setIcon(QIcon::fromTheme("system-software-update", symbolicIcon("view-refresh")));

    if (_btnOpenGraph)
        _btnOpenGraph->setIcon(AppHelpers::themedIcon("office-chart-line", ":/assets/graph.svg"));
}

void MainWindow::addToRecentFiles(const QString &filename)
{
    QStringList recent = settings.value("recentFiles/list").toStringList();
    recent.removeAll(filename);
    recent.prepend(filename);
    while (recent.size() > MaxRecentFiles)
        recent.removeLast();
    settings.setValue("recentFiles/list", recent);
    updateRecentFilesMenu();
}

void MainWindow::updateRecentFilesMenu()
{
    m_recentFilesMenu->clear();

    const QStringList recent = settings.value("recentFiles/list").toStringList();
    for (const QString &path : recent)
    {
        QAction *action = m_recentFilesMenu->addAction(QFileInfo(path).fileName());
        action->setToolTip(path);
        action->setStatusTip(path);
        connect(action, &QAction::triggered, this, [this, path]()
        {
            if (askSaveBecauseWorkspaceModified() != QMessageBox::Cancel)
                loadWorkspaceFromFile(path);
        });
    }

    m_recentFilesMenu->setEnabled(!recent.isEmpty());

    if (!recent.isEmpty())
    {
        m_recentFilesMenu->addSeparator();
        QAction *clearAction = m_recentFilesMenu->addAction(tr("Clear Recent Files"));
        connect(clearAction, &QAction::triggered, this, [this]()
        {
            settings.remove("recentFiles/list");
            updateRecentFilesMenu();
        });
    }
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    const auto cmd = askSaveBecauseWorkspaceModified();
    if (cmd == QMessageBox::Cancel)
    {
        event->ignore();
        return;
    }

    backend().stopMeasurement();
    if (cmd == QMessageBox::Save && !_workspaceFileName.isEmpty())
        saveWorkspaceToFile(_workspaceFileName);

    event->accept();

    settings.setValue("mainWindow/geometry", saveGeometry());
    settings.setValue("mainWindow/state", saveState());
    settings.setValue("mainWindow/maximized", isMaximized());
    settings.setValue("ui/restoreWindowGeometry", ui->actionRestore_Window->isChecked());

    for (int i = 0; i < ui->mainTabs->count(); i++)
    {
        QMainWindow *tab = qobject_cast<QMainWindow *>(ui->mainTabs->widget(i));
        if (tab)
            settings.setValue(QString("mainWindow/tab_%1_state").arg(i), tab->saveState());
    }

    QMainWindow::closeEvent(event);
}

bool MainWindow::isMaximizedWindow()
{
    return settings.value("mainWindow/maximized").toBool();
}

bool MainWindow::isDarkMode()
{
    return ThemeManager::instance().isDarkMode();
}

void MainWindow::updateMeasurementActions()
{
    const bool running = backend().isMeasurementRunning();
    ui->actionStart_Measurement->setEnabled(!running);
    ui->actionSetup->setEnabled(!running);
    ui->actionStop_Measurement->setEnabled(running);

    ui->btnStartMeasurement->setEnabled(!running);
    ui->btnSetupMeasurement->setEnabled(!running);
    ui->btnStopMeasurement->setEnabled(running);
}

static RecordingConfig loadRecordingConfig(QSettings &settings)
{
    const RecordingConfig defaults;
    const QString defaultFolder = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                                      .filePath(QStringLiteral("CANgaroo"));

    const QString storedFormat = settings.value("recording/format", traceFormatName(defaults.format)).toString();
    const auto parsedFormat = traceFormatFromName(storedFormat);
    if (!parsedFormat.has_value())
    {
        log_warning(QStringLiteral("Recording format '%1' is no longer supported, using '%2'")
                        .arg(storedFormat, traceFormatName(defaults.format)));
    }
    const TraceFileFormat format = parsedFormat.value_or(defaults.format);

    return RecordingConfig{
        .folder = settings.value("recording/folder", defaultFolder).toString(),
        .fileNamePattern = settings.value("recording/fileNamePattern", defaults.fileNamePattern).toString(),
        .format = format,
        .splitSizeMb = settings.value("recording/splitSizeMb", defaults.splitSizeMb).toInt(),
        .stayArmed = settings.value("recording/stayArmed", defaults.stayArmed).toBool(),
        .recordDuringReplay = settings.value("recording/recordDuringReplay", defaults.recordDuringReplay).toBool(),
    };
}

static void saveRecordingConfig(QSettings &settings, const RecordingConfig &config)
{
    settings.setValue("recording/folder", config.folder);
    settings.setValue("recording/fileNamePattern", config.fileNamePattern);
    settings.setValue("recording/format", traceFormatName(config.format));
    settings.setValue("recording/splitSizeMb", config.splitSizeMb);
    settings.setValue("recording/stayArmed", config.stayArmed);
    settings.setValue("recording/recordDuringReplay", config.recordDuringReplay);
}

void MainWindow::initRecording()
{
    TraceRecorder *recorder = backend().getTraceRecorder();
    recorder->setConfig(loadRecordingConfig(settings));

    _actionRecord = new QAction(tr("&Record Live to File"), this);
    _actionRecord->setCheckable(true);
    _actionRecord->setShortcut(QKeySequence(QStringLiteral("Ctrl+R")));
    _actionRecord->setIconText(tr("Record"));
    _actionRecord->setToolTip(tr("Write incoming frames directly to file without the in-memory limit (Ctrl+R)"));
    _actionRecord->setIcon(QIcon::fromTheme(QStringLiteral("media-record")));

    auto *actionRecordOptions = new QAction(tr("Recording &Settings..."), this);
    auto *actionOpenFolder = new QAction(tr("Open Recording &Folder"), this);
    _actionRecordOptions = actionRecordOptions;
    _actionOpenFolder = actionOpenFolder;

    ui->menu_Trace->addSeparator();
    ui->menu_Trace->addAction(_actionRecord);
    ui->menu_Trace->addAction(actionRecordOptions);
    ui->menu_Trace->addAction(actionOpenFolder);

    auto *recordMenu = new QMenu(this);
    recordMenu->addAction(actionRecordOptions);
    recordMenu->addAction(actionOpenFolder);
    recordMenu->addSeparator();
    if (_actionExportFull)
        recordMenu->addAction(_actionExportFull);

    _btnRecord = new QToolButton(this);
    _btnRecord->setObjectName(QStringLiteral("btnRecord"));
    _btnRecord->setDefaultAction(_actionRecord);
    _btnRecord->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    _btnRecord->setPopupMode(QToolButton::MenuButtonPopup);
    _btnRecord->setMenu(recordMenu);
    _btnRecord->setCursor(Qt::PointingHandCursor);

    _recordStatusLabel = new QLabel(this);
    _recordStatusLabel->setVisible(false);

    // Controls layout: Start, Stop, spacer, Setup, Graph, [here], stretch
    ui->horizontalLayoutControls->insertSpacing(6, 30);
    ui->horizontalLayoutControls->insertWidget(7, _btnRecord);
    ui->horizontalLayoutControls->insertWidget(8, _recordStatusLabel);

    _recordStatusTimer = new QTimer(this);
    _recordStatusTimer->setInterval(1000);

    connect(_actionRecord, &QAction::toggled, recorder, &TraceRecorder::setArmed);
    connect(recorder, &TraceRecorder::armedChanged, this, [this](bool armed)
    {
        _actionRecord->setChecked(armed);
        updateRecordingStatus();
    });
    connect(recorder, &TraceRecorder::recordingStarted, this, [this]()
    {
        _recordStatusTimer->start();
        updateRecordingStatus();
    });
    connect(recorder, &TraceRecorder::recordingStopped, this, [this]()
    {
        _recordStatusTimer->stop();
        updateRecordingStatus();
    });
    connect(recorder, &TraceRecorder::fileRotated, this, &MainWindow::updateRecordingStatus);
    connect(_recordStatusTimer, &QTimer::timeout, this, &MainWindow::updateRecordingStatus);

    connect(actionRecordOptions, &QAction::triggered, this, &MainWindow::showRecordingDialog);
    connect(actionOpenFolder, &QAction::triggered, this, [recorder]()
    {
        const QString folder = recorder->config().folder;
        QDir().mkpath(folder);
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    });

    updateRecordingStatus();
}

void MainWindow::showRecordingDialog()
{
    TraceRecorder *recorder = backend().getTraceRecorder();
    RecordingDialog dlg(recorder->config(), this);
    if (dlg.exec() != QDialog::Accepted)
        return;

    const RecordingConfig config = dlg.config();
    saveRecordingConfig(settings, config);
    recorder->setConfig(config);
    updateRecordingStatus();
}

void MainWindow::updateRecordingStatus()
{
    const TraceRecorder *recorder = backend().getTraceRecorder();

    if (recorder->isRecording())
    {
        const qint64 secs = std::max<qint64>(0, recorder->recordingStartTime().secsTo(QDateTime::currentDateTime()));
        const QString elapsed = QStringLiteral("%1:%2:%3")
                                    .arg(secs / 3600, 2, 10, QLatin1Char('0'))
                                    .arg((secs / 60) % 60, 2, 10, QLatin1Char('0'))
                                    .arg(secs % 60, 2, 10, QLatin1Char('0'));

        _recordStatusLabel->setText(tr("● REC  %1  ·  %2  ·  %3")
                                        .arg(QFileInfo(recorder->currentFilePath()).fileName(),
                                             locale().formattedDataSize(recorder->totalBytesWritten()),
                                             elapsed));
        _recordStatusLabel->setToolTip(tr("%1\n%2 frames written")
                                           .arg(QDir::toNativeSeparators(recorder->currentFilePath()))
                                           .arg(recorder->framesWritten()));
        _recordStatusLabel->setStyleSheet(
            QStringLiteral("QLabel { color: %1; font-weight: bold; }")
                .arg(ThemeManager::instance().colors().statusError.name()));
        _recordStatusLabel->setVisible(true);
    }
    else if (recorder->isArmed())
    {
        const QString folderName = QFileInfo(recorder->config().folder).fileName();
        const QString fmt = traceFormatExtension(recorder->config().format).toUpper();
        _recordStatusLabel->setText(tr("REC armed → %1 (%2)")
                                        .arg(folderName.isEmpty() ? recorder->config().folder : folderName, fmt));
        _recordStatusLabel->setToolTip(tr("Starts with measurement. Output folder:\n%1")
                                           .arg(QDir::toNativeSeparators(recorder->config().folder)));
        _recordStatusLabel->setStyleSheet(QString());
        _recordStatusLabel->setVisible(true);
    }
    else
    {
        _recordStatusLabel->setVisible(false);
    }
}

void MainWindow::initTriggerCapture()
{
    TriggerCaptureManager *mgr = backend().getTriggerCaptureManager();
    if (!mgr) return;

    TriggerCaptureConfig defaultCfg = mgr->config();
    if (defaultCfg.outputFolder.isEmpty()) {
        defaultCfg.outputFolder = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                                      .filePath(QStringLiteral("CANgaroo/Triggers"));
        mgr->setConfig(defaultCfg);
    }

    _actionTriggerCapture = new QAction(tr("&Trigger Capture..."), this);
    _actionTriggerCapture->setToolTip(tr("Save frames before and after a trigger condition fires"));
    ui->menu_Trace->addSeparator();
    ui->menu_Trace->addAction(_actionTriggerCapture);

    _btnTriggerCapture = new QToolButton(this);
    _btnTriggerCapture->setText(tr("Trigger"));
    _btnTriggerCapture->setToolTip(tr("Save frames before and after a trigger condition fires"));
    _btnTriggerCapture->setCursor(Qt::PointingHandCursor);
    _btnTriggerCapture->setCheckable(true);
    connect(_btnTriggerCapture, &QToolButton::clicked, this, &MainWindow::showTriggerCaptureDialog);
    connect(_actionTriggerCapture, &QAction::triggered, this, &MainWindow::showTriggerCaptureDialog);

    _triggerStatusLabel = new QLabel(this);
    _triggerStatusLabel->setVisible(false);

    ui->horizontalLayoutControls->insertWidget(9, _btnTriggerCapture);
    ui->horizontalLayoutControls->insertWidget(10, _triggerStatusLabel);

    connect(mgr, &TriggerCaptureManager::armedChanged, this, &MainWindow::updateTriggerStatus);
    connect(mgr, &TriggerCaptureManager::triggered, this, [this](const QString &reason, double) {
        updateTriggerStatus();
        statusBar()->showMessage(tr("Trigger fired: %1 (capturing post-trigger window...)").arg(reason), 5000);
    });
    connect(mgr, &TriggerCaptureManager::captureSaved, this, [this](const QString &path, int frames, const QString &reason) {
        updateTriggerStatus();
        statusBar()->showMessage(tr("Trigger capture saved (%1 frames): %2 [%3]")
                                     .arg(frames)
                                     .arg(QFileInfo(path).fileName(), reason),
                                 8000);
    });
    connect(mgr, &TriggerCaptureManager::captureFailed, this, [this](const QString &err) {
        updateTriggerStatus();
        statusBar()->showMessage(tr("Trigger capture failed: %1").arg(err), 8000);
    });

    updateTriggerStatus();
}

void MainWindow::showTriggerCaptureDialog()
{
    TriggerCaptureManager *mgr = backend().getTriggerCaptureManager();
    if (!mgr) return;

    TriggerCaptureDialog dlg(mgr->config(), mgr->isArmed(), this);
    if (dlg.exec() == QDialog::Accepted) {
        mgr->setConfig(dlg.config());
        mgr->setArmed(dlg.shouldArm());
    }
    updateTriggerStatus();
}

void MainWindow::updateTriggerStatus()
{
    TriggerCaptureManager *mgr = backend().getTriggerCaptureManager();
    if (!mgr || !_btnTriggerCapture || !_triggerStatusLabel) return;

    const ThemeColors &tc = ThemeManager::instance().colors();
    const bool armed = mgr->isArmed();
    _btnTriggerCapture->setChecked(armed);

    if (mgr->isCapturingPostTrigger()) {
        _triggerStatusLabel->setText(tr("TRIG CAPTURING..."));
        _triggerStatusLabel->setStyleSheet(QStringLiteral("QLabel { color: %1; font-weight: bold; }").arg(tc.statusError.name()));
        _triggerStatusLabel->setVisible(true);
    } else if (armed) {
        _triggerStatusLabel->setText(tr("TRIG ARMED (%1)").arg(mgr->captureCount()));
        _triggerStatusLabel->setStyleSheet(QStringLiteral("QLabel { color: %1; font-weight: bold; }").arg(tc.statusWarning.name()));
        _triggerStatusLabel->setVisible(true);
    } else {
        _triggerStatusLabel->setVisible(false);
    }
}

void MainWindow::initDisconnectBanner()
{
    _disconnectBanner = new QWidget(this);
    _disconnectBanner->setObjectName(QStringLiteral("disconnectBanner"));
    _disconnectBanner->setVisible(false);

    auto *row = new QHBoxLayout(_disconnectBanner);
    row->setContentsMargins(10, 6, 10, 6);
    row->setSpacing(8);

    _disconnectBannerLabel = new QLabel(this);
    _disconnectBannerLabel->setWordWrap(true);
    _btnBannerRebind = new QPushButton(tr("Rebind && Resume"), _disconnectBanner);
    _btnBannerRebind->setCursor(Qt::PointingHandCursor);
    _btnBannerDismiss = new QPushButton(tr("Dismiss"), _disconnectBanner);
    _btnBannerDismiss->setCursor(Qt::PointingHandCursor);

    row->addWidget(_disconnectBannerLabel, 1);
    row->addWidget(_btnBannerRebind);
    row->addWidget(_btnBannerDismiss);

    ui->verticalLayout->insertWidget(1, _disconnectBanner);

    connect(_btnBannerRebind, &QPushButton::clicked, this, &MainWindow::onManualRebindClicked);
    connect(_btnBannerDismiss, &QPushButton::clicked, _disconnectBanner, &QWidget::hide);
    connect(&backend(), &Backend::interfaceConnectionLost,
            this, &MainWindow::onInterfaceConnectionLost, Qt::QueuedConnection);
    connect(&backend(), &Backend::beginMeasurement, _disconnectBanner, &QWidget::hide);

    applyDisconnectBannerTheme();
}

void MainWindow::applyDisconnectBannerTheme()
{
    if (!_disconnectBanner || !_disconnectBannerLabel) return;
    const ThemeColors &tc = ThemeManager::instance().colors();
    _disconnectBanner->setStyleSheet(
        QStringLiteral("QWidget#disconnectBanner { background-color: %1; border-bottom: 1px solid %2; }")
            .arg(tc.bannerWarningBg.name(), tc.bannerWarningBorder.name()));
    _disconnectBannerLabel->setStyleSheet(
        QStringLiteral("QLabel { color: %1; font-weight: bold; }").arg(tc.bannerWarningText.name()));
}

void MainWindow::onInterfaceConnectionLost(const QString &interfaceName, const QString &reason)
{
    _disconnectBannerInterface = interfaceName;
    _disconnectBannerReason = reason;
    updateDisconnectBannerText();
    _disconnectBanner->setVisible(true);
    statusBar()->showMessage(tr("Interface '%1' disconnected — please manually rebind.").arg(interfaceName), 10000);

    const QString detail = reason.isEmpty() ? tr("USB/CAN device disconnected") : reason;
    auto *msgBox = new QMessageBox(QMessageBox::Warning,
                                   tr("USB / CAN Interface Disconnected"),
                                   tr("Interface '%1' lost connection (%2).\n\n"
                                      "Existing Trace and Graph data have been preserved.\n"
                                      "Please reconnect the USB cable and click \"Rebind & Resume\" in the top banner or Hardware dialog.")
                                       .arg(interfaceName, detail),
                                   QMessageBox::Ok,
                                   this);
    msgBox->setAttribute(Qt::WA_DeleteOnClose);
    msgBox->setModal(false);
    msgBox->show();
}

void MainWindow::updateDisconnectBannerText()
{
    if (!_disconnectBannerLabel || _disconnectBannerInterface.isEmpty())
        return;
    const QString detail = _disconnectBannerReason.isEmpty()
                               ? tr("USB/CAN device disconnected")
                               : _disconnectBannerReason;
    _disconnectBannerLabel->setText(
        tr("Interface '%1' disconnected (%2). Reconnect the USB adapter, then click \"Rebind & Resume\" to restore measurement without losing trace/graph data.")
            .arg(_disconnectBannerInterface, detail));
}

void MainWindow::onManualRebindClicked()
{
    QString err;
    if (backend().rebindAndResume(&err)) {
        _disconnectBanner->setVisible(false);
        statusBar()->showMessage(tr("Interfaces rebound and measurement resumed (trace preserved)."), 5000);
        return;
    }

    QMessageBox::warning(this,
                         tr("Rebind & Resume Failed"),
                         tr("Could not rebind configured interface(s):\n%1\n\n"
                            "Please verify the USB adapter is plugged in and try again, or open Measurement Setup.")
                             .arg(err.isEmpty() ? tr("No matching hardware found.") : err));
}

Backend &MainWindow::backend()
{
    return Backend::instance();
}

QMainWindow *MainWindow::createTab(const QString &title, const char *titleSource)
{
    auto *mm = new QMainWindow(this);
    // Allow docks to be rearranged/resized by the user (needed for the
    // split/tabified default layout built in createTraceWindow()).
    mm->setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowTabbedDocks
                       | QMainWindow::AllowNestedDocks);
    mm->setDockNestingEnabled(true);
    QPalette pal(QApplication::palette());
    pal.setColor(QPalette::Window, tabBackgroundColor());
    mm->setAutoFillBackground(true);
    mm->setPalette(pal);
    if (titleSource)
        mm->setProperty("i18nTitleSource", QString::fromLatin1(titleSource));
    ui->mainTabs->addTab(mm, titleSource ? tr(titleSource) : title);
    // Keep at least one tab: only show close buttons once a second tab exists
    // so the window can never end up without a workspace view.
    ui->mainTabs->setTabsClosable(ui->mainTabs->count() > 1);
    return mm;
}

QMainWindow *MainWindow::currentTab()
{
    return qobject_cast<QMainWindow *>(ui->mainTabs->currentWidget());
}

void MainWindow::closeTab(int index)
{
    if (index < 0 || index >= ui->mainTabs->count() || ui->mainTabs->count() <= 1)
        return;

    QWidget *page = ui->mainTabs->widget(index);
    ui->mainTabs->removeTab(index);
    delete page;

    ui->mainTabs->setTabsClosable(ui->mainTabs->count() > 1);
    setWorkspaceModified(true);
}

void MainWindow::stopAndClearMeasurement()
{
    backend().stopMeasurement();
    // Drain pending cross-thread signals so no in-flight message arrives after the trace is cleared.
    QCoreApplication::processEvents();
    backend().clearTrace();
    backend().clearLog();
}

void MainWindow::clearWorkspace()
{
    while (ui->mainTabs->count() > 0)
    {
        QWidget *w = ui->mainTabs->widget(0);
        ui->mainTabs->removeTab(0);
        delete w;
    }

    // Close standalone windows to prevent dangling pointers to signals.
    while (!_standaloneGraphWindows.isEmpty())
    {
        GraphWindow *gw = _standaloneGraphWindows.takeFirst();
        if (gw)
            gw->close();
    }


    _workspaceFileName.clear();
    _setupFromWorkspace = false;
    setWorkspaceModified(false);
}

bool MainWindow::loadWorkspaceTab(QDomElement el)
{
    QMainWindow *mw = nullptr;
    const QString type = el.attribute("type");
    QString title = el.attribute("title");
    // Workspaces saved in another language carry the localized tab title; map the
    // known defaults back onto the untranslated source so the language switch
    // keeps working after loading.
    if (title == QLatin1String("Trace") || title == tr("Trace"))
        title = QString();
    else if (title == QLatin1String("Graph") || title == tr("Graph"))
        title = QString();
    if (type == "TraceWindow")
        mw = createTraceWindow(title);
    else if (type == "GraphWindow")
        mw = createGraphWindow(title);
    else
        return false;

    if (mw)
    {
        ConfigurableWidget *mdi = dynamic_cast<ConfigurableWidget *>(mw->centralWidget());
        if (mdi)
            mdi->loadXML(backend(), el);

        // Load TxGeneratorWindow dock content (cyclic frames) if present.
        TxGeneratorWindow *gen = mw->findChild<TxGeneratorWindow *>();
        QDomElement genEl = el.firstChildElement("txgeneratorwindow");
        if (gen && !genEl.isNull())
            gen->loadXML(backend(), genEl);

        // Workspaces from before the Python window was dropped still carry a
        // <scriptwindow> element; it is ignored rather than failing the load.
        if (!el.firstChildElement("scriptwindow").isNull())
        {
            log_info(QString(tr("Ignoring scriptwindow section from workspace; Python scripting is no longer available")));
        }

        // Load GraphWindow dock content (active signals, view type, duration) if present.
        GraphWindow *graph = mw->findChild<GraphWindow *>();
        QDomElement graphEl = el.firstChildElement("graphwindow");
        if (graph && !graphEl.isNull())
            graph->loadXML(backend(), graphEl);

        // Load MotorView dock content (configured motors) if present.
        MotorView *motors = mw->findChild<MotorView *>();
        QDomElement motorEl = el.firstChildElement("motorview");
        if (motors && !motorEl.isNull())
            motors->loadXML(backend(), motorEl);

        // Restore dock layout state (splits, tabification, sizes).
        // Deferred so it runs after the default layout timer from createTraceWindow().
        const QString dockState = el.attribute("dockstate");
        if (!dockState.isEmpty())
        {
            QByteArray state = QByteArray::fromBase64(dockState.toLatin1());
            QTimer::singleShot(0, mw, [mw, state]() { mw->restoreState(state); });
        }
    }

    return true;
}

bool MainWindow::loadWorkspaceSetup(QDomElement el)
{
    MeasurementSetup setup(&backend());
    if (setup.loadXML(backend(), el))
    {
        backend().setSetup(setup);
        return true;
    }
    return false;
}

void MainWindow::loadWorkspaceFromFile(const QString &filename)
{
    QFile file(filename);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        log_error(QString(tr("Cannot open workspace settings file: %1")).arg(filename));
        return;
    }

    QDomDocument doc;
    if (!doc.setContent(&file))
    {
        file.close();
        log_error(QString(tr("Cannot load settings from file: %1")).arg(filename));
        return;
    }
    file.close();

    stopAndClearMeasurement();
    clearWorkspace();

    QDomElement root = doc.documentElement();
    if (root.tagName() != "cangaroo-workspace")
    {
        log_error(QString("Invalid workspace file format: %1").arg(filename));
        return;
    }

    QDomElement tabsRoot = root.firstChildElement("tabs");
    QDomNodeList tabs = tabsRoot.elementsByTagName("tab");
    for (int i = 0; i < tabs.length(); i++)
    {
        if (!loadWorkspaceTab(tabs.item(i).toElement()))
            log_warning(QString(tr("Could not read window %1 from file: %2")).arg(QString::number(i), filename));
    }

    QDomElement setupRoot = root.firstChildElement("setup");
    if (loadWorkspaceSetup(setupRoot))
    {
        _setupFromWorkspace = true;
        _workspaceFileName = filename;
        addToRecentFiles(filename);
    }
    else
    {
        log_error(QString(tr("Unable to read measurement setup from workspace config file: %1")).arg(filename));
    }

    // Workspaces from before the CAN gateway window was dropped still carry a
    // <gatewaywindow> element; it is ignored rather than failing the load.
    if (!root.firstChildElement("gatewaywindow").isNull())
    {
        log_info(QString(tr("Ignoring gatewaywindow section from workspace; the CAN gateway is no longer available")));
    }

    if (ui->mainTabs->count() > 0)
        ui->mainTabs->setCurrentIndex(0);

    setWorkspaceModified(false);
}

bool MainWindow::saveWorkspaceToFile(const QString &filename)
{
    QDomDocument doc;
    QDomElement root = doc.createElement("cangaroo-workspace");
    root.setAttribute("cangaroo-version", QCoreApplication::applicationVersion());
    root.setAttribute("workspace-version", WORKSPACE_VERSION);
    doc.appendChild(root);

    QDomElement tabsRoot = doc.createElement("tabs");
    root.appendChild(tabsRoot);

    for (int i = 0; i < ui->mainTabs->count(); i++)
    {
        QMainWindow *w = qobject_cast<QMainWindow *>(ui->mainTabs->widget(i));
        if (!w)
            continue;

        QDomElement tabEl = doc.createElement("tab");
        // Store the untranslated source title for default tabs so a workspace
        // saved in one language still uses localized titles after loading.
        const QString titleSource = w->property("i18nTitleSource").toString();
        tabEl.setAttribute("title", titleSource.isEmpty() ? ui->mainTabs->tabText(i) : titleSource);

        ConfigurableWidget *mdi = dynamic_cast<ConfigurableWidget *>(w->centralWidget());
        if (!mdi || !mdi->saveXML(backend(), doc, tabEl))
        {
            log_error(QString(tr("Cannot save window settings to file: %1")).arg(filename));
            return false;
        }

        // Save dock layout state so splits/tabification/sizes are preserved.
        tabEl.setAttribute("dockstate", QString::fromLatin1(w->saveState().toBase64()));

        // Save TxGeneratorWindow dock content (cyclic frames) as a sibling element.
        TxGeneratorWindow *gen = w->findChild<TxGeneratorWindow *>();
        if (gen)
        {
            QDomElement genEl = doc.createElement("txgeneratorwindow");
            gen->saveXML(backend(), doc, genEl);
            tabEl.appendChild(genEl);
        }

        // Save GraphWindow dock content (active signals, view type, duration).
        GraphWindow *graph = w->findChild<GraphWindow *>();
        if (graph)
        {
            QDomElement graphEl = doc.createElement("graphwindow");
            graph->saveXML(backend(), doc, graphEl);
            tabEl.appendChild(graphEl);
        }

        // Save MotorView dock content (configured motors).
        MotorView *motors = w->findChild<MotorView *>();
        if (motors)
        {
            QDomElement motorEl = doc.createElement("motorview");
            motors->saveXML(backend(), doc, motorEl);
            tabEl.appendChild(motorEl);
        }

        tabsRoot.appendChild(tabEl);
    }

    QDomElement setupRoot = doc.createElement("setup");
    if (!backend().getSetup().saveXML(backend(), doc, setupRoot))
    {
        log_error(QString(tr("Cannot save measurement setup to file: %1")).arg(filename));
        return false;
    }
    root.appendChild(setupRoot);

    QFile outFile(filename);
    if (!outFile.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        log_error(QString(tr("Cannot open workspace file for writing: %1")).arg(filename));
        return false;
    }

    QTextStream stream(&outFile);
    stream << doc.toString();
    outFile.close();

    _workspaceFileName = filename;
    setWorkspaceModified(false);
    addToRecentFiles(filename);
    log_info(QString(tr("Saved workspace settings to file: %1")).arg(filename));
    return true;
}

void MainWindow::newWorkspace()
{
    if (askSaveBecauseWorkspaceModified() != QMessageBox::Cancel)
    {
        stopAndClearMeasurement();
        clearWorkspace();
        createTraceWindow();
        backend().setDefaultSetup();
        _workspaceFileName.clear();
        setWorkspaceModified(false);
    }
}

void MainWindow::loadWorkspace()
{
    if (askSaveBecauseWorkspaceModified() != QMessageBox::Cancel)
    {
        const QString filename = QFileDialog::getOpenFileName(
            this, tr("Open workspace configuration"), "",
            tr("Workspace config files (*.cangaroo)"));
        if (!filename.isNull())
            loadWorkspaceFromFile(filename);
    }
}

bool MainWindow::saveWorkspace()
{
    if (_workspaceFileName.isEmpty())
        return saveWorkspaceAs();
    return saveWorkspaceToFile(_workspaceFileName);
}

bool MainWindow::saveWorkspaceAs()
{
    QString filename = QFileDialog::getSaveFileName(
        this, tr("Save workspace configuration"), "",
        tr("Workspace config files (*.cangaroo)"));
    if (filename.isNull())
        return false;

    if (!filename.endsWith(".cangaroo", Qt::CaseInsensitive))
        filename += ".cangaroo";

    return saveWorkspaceToFile(filename);
}

void MainWindow::setWorkspaceModified(bool modified)
{
    _workspaceModified = modified;

    QString title = baseWindowTitle();
    if (!_workspaceFileName.isEmpty())
        title += " - " + QFileInfo(_workspaceFileName).fileName();
    if (_workspaceModified)
        title += '*';

    setWindowTitle(title);
}

int MainWindow::askSaveBecauseWorkspaceModified()
{
    if (!_workspaceModified)
        return QMessageBox::Discard;

    if (settings.value("ui/skipSaveWorkspacePrompt", false).toBool())
        return QMessageBox::Discard;

    QMessageBox msgBox;
    msgBox.setText(tr("The current workspace has been modified."));
    msgBox.setInformativeText(tr("Do you want to save your changes?"));
    msgBox.setStandardButtons(QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    msgBox.setDefaultButton(QMessageBox::Save);

    msgBox.button(QMessageBox::Save)->setIcon(style()->standardIcon(QStyle::SP_DialogSaveButton));
    msgBox.button(QMessageBox::Discard)->setIcon(style()->standardIcon(QStyle::SP_DialogDiscardButton));
    msgBox.button(QMessageBox::Cancel)->setIcon(style()->standardIcon(QStyle::SP_DialogCancelButton));

    auto *doNotAskCheck = new QCheckBox(tr("Do not ask again (always discard)"), &msgBox);
    msgBox.setCheckBox(doNotAskCheck);

    msgBox.setWindowFlag(Qt::FramelessWindowHint);
    msgBox.setStyleSheet(QStringLiteral("QMessageBox { border: 3px solid palette(highlight); padding: 10px; }"));

    msgBox.adjustSize();
    const QPoint center = mapToGlobal(rect().center());
    msgBox.move(center.x() - msgBox.width() / 2, center.y() - msgBox.height() / 2);

    const int result = msgBox.exec();

    if (doNotAskCheck->isChecked())
        settings.setValue("ui/skipSaveWorkspacePrompt", true);

    if (result == QMessageBox::Save && !saveWorkspace())
        return QMessageBox::Cancel;  // save failed — do not close

    return result;
}

QMainWindow *MainWindow::createTraceWindow(const QString &title)
{
    QMainWindow *mm = createTab(title.isNull() ? tr("Trace") : title,
                                title.isNull() ? "Trace" : nullptr);
    auto *trace = new TraceWindow(mm, backend());
    mm->setCentralWidget(trace);

    QDockWidget *dockLogWidget      = addLogWidget(mm);
    QDockWidget *dockStatusWidget   = addStatusWidget(mm);
    QDockWidget *dockGeneratorWidget = addTxGeneratorWidget(mm);
    QDockWidget *dockGraphWidget    = addGraphWidget(mm);
    QDockWidget *dockReplayWidget   = addReplayWidget(mm);
    QDockWidget *dockMotorWidget    = addMotorWidget(mm);
    QDockWidget *dockRawTxWidget    = addRawTxWidget(mm);

    // splitDockWidget must come before tabifyDockWidget: tabify only works on docks
    // that are already placed in the same area of the same QMainWindow.
    mm->splitDockWidget(dockGeneratorWidget, dockLogWidget, Qt::Horizontal);
    mm->splitDockWidget(dockGraphWidget, dockLogWidget, Qt::Horizontal);
    mm->splitDockWidget(dockReplayWidget, dockLogWidget, Qt::Horizontal);
    mm->splitDockWidget(dockMotorWidget, dockLogWidget, Qt::Horizontal);
    mm->splitDockWidget(dockRawTxWidget, dockLogWidget, Qt::Horizontal);
    // Message View is the first tab of the bottom-right dock group, so a new
    // Trace window shows it by default instead of the Generator View.
    mm->tabifyDockWidget(dockRawTxWidget, dockGeneratorWidget);
    mm->tabifyDockWidget(dockGeneratorWidget, dockGraphWidget);
    mm->tabifyDockWidget(dockGraphWidget, dockReplayWidget);
    mm->tabifyDockWidget(dockReplayWidget, dockMotorWidget);
    mm->splitDockWidget(dockStatusWidget, dockLogWidget, Qt::Horizontal);
    mm->tabifyDockWidget(dockStatusWidget, dockLogWidget);

    // Deferred resize so it runs after the event loop settles.
    QTimer::singleShot(0, mm, [mm, dockLogWidget, dockGeneratorWidget, dockStatusWidget, dockReplayWidget, dockMotorWidget, dockRawTxWidget]()
    {
        dockStatusWidget->show();
        dockStatusWidget->raise();
        dockGeneratorWidget->show();
        dockRawTxWidget->show();
        dockRawTxWidget->raise();

        mm->resizeDocks({dockLogWidget, dockGeneratorWidget, dockStatusWidget, dockReplayWidget, dockMotorWidget},
                        {600, 600, 600, 600, 600}, Qt::Vertical);
        mm->resizeDocks({dockLogWidget, dockGeneratorWidget, dockStatusWidget, dockReplayWidget, dockMotorWidget},
                        {1200, 1200, 1200, 1200, 1200}, Qt::Horizontal);
    });

    ui->mainTabs->setCurrentWidget(mm);
    return mm;
}

QMainWindow *MainWindow::createGraphWindow(const QString &title)
{
    QMainWindow *mm = createTab(title.isNull() ? tr("Graph") : title,
                                title.isNull() ? "Graph" : nullptr);
    mm->setCentralWidget(new GraphWindow(mm, backend()));
    addLogWidget(mm);
    return mm;
}

void MainWindow::createStandaloneGraphWindow()
{
    auto *gw = new GraphWindow(nullptr, backend());
    gw->setWindowTitle(tr("Standalone Graph"));
    gw->setAttribute(Qt::WA_DeleteOnClose);

    _standaloneGraphWindows.append(gw);
    connect(gw, &QObject::destroyed, this, [this, gw]()
            { _standaloneGraphWindows.removeAll(gw); });

    gw->show();
}

QDockWidget *MainWindow::makeDock(const QString &title, const char *titleSource,
                                   const QString &objectName,
                                   QWidget *content, QMainWindow *parent)
{
    const bool tabify = (parent == nullptr);
    if (!parent)
        parent = currentTab();
    if (!parent)
        return nullptr;

    // Snapshot existing bottom-area docks before adding the new one.
    QDockWidget *tabTarget = nullptr;
    if (tabify)
    {
        const auto existing = parent->findChildren<QDockWidget *>(QString{}, Qt::FindDirectChildrenOnly);
        for (QDockWidget *d : existing)
        {
            if (!d->isFloating() && parent->dockWidgetArea(d) == Qt::BottomDockWidgetArea)
                tabTarget = d;
        }
    }

    auto *dock = new QDockWidget(title, parent);
    dock->setObjectName(objectName);
    // A small explicit minimum keeps panel contents from freezing the dock
    // separator at their full size hint; the QSS paints the 6 px grab handle.
    dock->setMinimumSize(160, 80);
    // Remember the untranslated source so a runtime language switch can retranslate it.
    if (titleSource)
        dock->setProperty("i18nTitleSource", QString::fromLatin1(titleSource));
    dock->setWidget(content);
    parent->addDockWidget(Qt::BottomDockWidgetArea, dock);

    if (tabTarget)
    {
        parent->tabifyDockWidget(tabTarget, dock);
        dock->show();
        dock->raise();
    }

    return dock;
}

QDockWidget *MainWindow::addGraphWidget(QMainWindow *parent)
{
    return makeDock(tr("Graph"), "Graph", QStringLiteral("dock_graph"),
                    new GraphWindow(nullptr, backend()), parent);
}

QDockWidget *MainWindow::addRawTxWidget(QMainWindow *parent)
{
    QMainWindow *tab = parent ? parent : currentTab();
    if (!tab) { return nullptr; }

    auto *rawTx = new RawTxWindow(nullptr, backend());
    // The Message View header row is intrinsically wide; a scroll area keeps the
    // dock shrinkable so the bottom dock separator can actually be dragged.
    auto *rawTxScroll = new QScrollArea;
    rawTxScroll->setWidgetResizable(true);
    rawTxScroll->setFrameShape(QFrame::NoFrame);
    rawTxScroll->setWidget(rawTx);
    auto *dock = makeDock(tr("Message View"), "Message View", QStringLiteral("dock_rawtx"), rawTxScroll, parent);
    dock->installEventFilter(rawTx);
    if (auto *generator = tab->findChild<TxGeneratorWindow *>()) {
        connect(generator, &TxGeneratorWindow::messageSelected, rawTx, &RawTxWindow::setMessage);

        BusMessage message;
        QString name;
        BusInterfaceId interfaceId;
        CanDbMessage *dbMessage;
        if (generator->currentMessage(&message, &name, &interfaceId, &dbMessage)) {
            rawTx->setMessage(message, name, interfaceId, dbMessage);
        }
    }
    return dock;
}

QDockWidget *MainWindow::addLogWidget(QMainWindow *parent)
{
    return makeDock(tr("Log"), "Log", QStringLiteral("dock_log"),
                    new LogWindow(nullptr, backend()), parent);
}

QDockWidget *MainWindow::addStatusWidget(QMainWindow *parent)
{
    return makeDock(tr("BUS Status"), "BUS Status", QStringLiteral("dock_status"),
                    new CanStatusWindow(nullptr, backend()), parent);
}

QDockWidget *MainWindow::addTxGeneratorWidget(QMainWindow *parent)
{
    return makeDock(tr("Generator View"), "Generator View", QStringLiteral("dock_generator"),
                    new TxGeneratorWindow(nullptr, backend()), parent);
}

QDockWidget *MainWindow::addReplayWidget(QMainWindow *parent)
{
    return makeDock(tr("Replay"), "Replay", QStringLiteral("dock_replay"),
                    new ReplayWindow(nullptr, backend()), parent);
}

QDockWidget *MainWindow::addMotorWidget(QMainWindow *parent)
{
    return makeDock(tr("Motor View"), "Motor View", QStringLiteral("dock_motor"),
                    new MotorView(nullptr, backend()), parent);
}

void MainWindow::on_actionCan_Status_View_triggered()
{
    addStatusWidget();
}

bool MainWindow::showSetupDialog()
{
    MeasurementSetup new_setup(&backend());
    new_setup.cloneFrom(backend().getSetup());
    backend().setDefaultSetup();
    if (backend().getSetup().countNetworks() == new_setup.countNetworks())
        backend().setSetup(new_setup);
    else
        new_setup.cloneFrom(backend().getSetup());

    if (_setupDlg->showSetupDialog(new_setup))
    {
        if (!_setupDlg->isReflashNetworks())
            backend().setSetup(new_setup);

        setWorkspaceModified(true);
        _hasConfirmedSetup = true;
        return true;
    }
    return false;
}

void MainWindow::reloadInterfaces()
{
    backend().refreshInterfaces();
}

void MainWindow::showHardwareDialog()
{
    if (!_hardwareDlg)
    {
        _hardwareDlg = new HardwareDialog(backend(), this);
        _hardwareDlg->setAttribute(Qt::WA_DeleteOnClose);
    }
    _hardwareDlg->show();
    _hardwareDlg->raise();
    _hardwareDlg->activateWindow();
}

namespace {

void openSafeWebUrl(const QString &urlStr)
{
    const QUrl url(urlStr);
    if (url.isValid() && (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http")))
        QDesktopServices::openUrl(url);
}

QString formatDisplayVersion(const QString &version)
{
    const QString trimmed = version.trimmed();
    if (trimmed.isEmpty() || trimmed.compare(QLatin1String("dev"), Qt::CaseInsensitive) == 0)
        return trimmed.isEmpty() ? QStringLiteral("dev") : trimmed;
    if (trimmed.startsWith(QLatin1Char('v'), Qt::CaseInsensitive))
        return trimmed;
    return QLatin1Char('v') + trimmed;
}

} // namespace

void MainWindow::showUserGuide()
{
    if (!_helpDlg)
    {
        _helpDlg = new HelpDialog(this);
        _helpDlg->setAttribute(Qt::WA_DeleteOnClose);
    }
    _helpDlg->show();
    _helpDlg->raise();
    _helpDlg->activateWindow();
}

void MainWindow::showAboutDialog()
{
    const QString aboutText =
        tr("CANgaroo-jl\n"
           "Open Source CAN / CAN-FD bus analyzer\n"
           "Maintained by SJTU RoboMaster Team\n"
           "https://github.com/SJTU-RoboMaster-Team/CANgaroo-jl\n"
           "(Upstream: https://github.com/Schildkroet/CANgaroo)\n"
           "\n"
           "Version %1\n"
           "\n"
           "(c)2026 SJTU-RoboMaster-Team\n"
           "(c)2024-2026 Schildkroet\n"
           "(c)2015-2017 Hubert Denkmair\n"
           "(c)2018-2022 Ethan Zonca\n"
           "(c)2024 WeAct Studio\n"
           "(c)2025 Wikilift\n"
           "(c)2026 Jayachandran Dharuman\n"
           "\n"
           "CANgaroo is free software licensed\n"
           "under the GPL v2 license.")
            .arg(QCoreApplication::applicationVersion());
    QMessageBox::about(this, tr("About CANgaroo"), aboutText);
}

void MainWindow::checkForUpdates()
{
    if (!_updateChecker)
    {
        _updateChecker = new UpdateChecker(this);
        connect(_updateChecker, &UpdateChecker::checkFinished,
                this, &MainWindow::handleUpdateCheckFinished);
        connect(_updateChecker, &UpdateChecker::checkCancelled,
                this, &MainWindow::closeUpdateProgressDialog);
    }

    if (_updateChecker->isChecking())
    {
        if (_updateProgressDlg)
        {
            _updateProgressDlg->show();
            _updateProgressDlg->raise();
            _updateProgressDlg->activateWindow();
        }
        return;
    }

    closeUpdateProgressDialog();
    auto *progress = new QProgressDialog(
        tr("Checking for updates from %1...").arg(_updateChecker->repository()),
        tr("Cancel"),
        0, 0, this);
    progress->setWindowTitle(tr("Check for Updates"));
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->setAutoClose(false);
    progress->setAutoReset(false);
    connect(progress, &QProgressDialog::canceled, _updateChecker, &UpdateChecker::cancel);
    _updateProgressDlg = progress;
    progress->show();

    _updateChecker->checkForUpdates(QCoreApplication::applicationVersion());
}

void MainWindow::closeUpdateProgressDialog()
{
    if (!_updateProgressDlg)
        return;
    QProgressDialog *dlg = _updateProgressDlg.data();
    _updateProgressDlg.clear();
    disconnect(dlg, nullptr, this, nullptr);
    if (_updateChecker)
        disconnect(dlg, nullptr, _updateChecker, nullptr);
    dlg->hide();
    dlg->deleteLater();
}

void MainWindow::handleUpdateCheckFinished(const UpdateCheckResult &result)
{
    closeUpdateProgressDialog();

    const QString repoText = result.repository.isEmpty()
        ? QString::fromLatin1(UpdateChecker::defaultRepository())
        : result.repository;

    switch (result.status)
    {
    case UpdateCheckResult::Status::UpToDate:
    {
        QMessageBox::information(
            this,
            tr("Check for Updates"),
            tr("You are already using the latest version (%1).\n\nUpdate source: %2")
                .arg(formatDisplayVersion(result.currentVersion), repoText));
        break;
    }
    case UpdateCheckResult::Status::DevBuild:
    {
        QMessageBox msgBox(this);
        msgBox.setIcon(QMessageBox::Information);
        msgBox.setWindowTitle(tr("Check for Updates"));
        msgBox.setText(tr("You are running a development build (%1).\n\n"
                          "Latest version in %2: %3")
                           .arg(formatDisplayVersion(result.currentVersion),
                                repoText,
                                result.latestTag));
        QPushButton *openBtn = msgBox.addButton(tr("Open Release Page"), QMessageBox::ActionRole);
        msgBox.addButton(QMessageBox::Close);
        msgBox.exec();
        if (msgBox.clickedButton() == openBtn)
            openSafeWebUrl(result.releasePageUrl);
        break;
    }
    case UpdateCheckResult::Status::UpdateAvailable:
        showUpdateAvailableDialog(result);
        break;
    case UpdateCheckResult::Status::Error:
    {
        QMessageBox msgBox(this);
        msgBox.setIcon(QMessageBox::Warning);
        msgBox.setWindowTitle(tr("Check for Updates"));
        msgBox.setText(tr("Failed to check for updates from %1.").arg(repoText));
        msgBox.setInformativeText(result.errorMessage);
        QPushButton *openBtn = msgBox.addButton(tr("Open Releases Page"), QMessageBox::ActionRole);
        msgBox.addButton(QMessageBox::Close);
        msgBox.exec();
        if (msgBox.clickedButton() == openBtn)
            openSafeWebUrl(result.releasePageUrl);
        break;
    }
    }
}

void MainWindow::showUpdateAvailableDialog(const UpdateCheckResult &result)
{
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Update Available"));
    dlg.setMinimumWidth(460);

    auto *layout = new QVBoxLayout(&dlg);

    auto *headerLabel = new QLabel(tr("A new version of CANgaroo is available!"), &dlg);
    QFont headerFont = headerLabel->font();
    headerFont.setBold(true);
    headerLabel->setFont(headerFont);
    layout->addWidget(headerLabel);

    auto *form = new QFormLayout();
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("Current version:"), new QLabel(formatDisplayVersion(result.currentVersion), &dlg));

    QString latestDisplay = formatDisplayVersion(result.latestVersion);
    if (result.sourceKind == UpdateSourceKind::TagFallback)
        latestDisplay += tr(" (tag %1)").arg(result.latestTag);
    form->addRow(tr("Latest version:"), new QLabel(latestDisplay, &dlg));

    auto *sourceLabel = new QLabel(
        QStringLiteral("<a href=\"%1\">%2</a>")
            .arg(UpdateChecker::repositoryWebUrl(result.repository).toHtmlEscaped(),
                 result.repository.toHtmlEscaped()),
        &dlg);
    sourceLabel->setOpenExternalLinks(true);
    sourceLabel->setTextInteractionFlags(Qt::TextBrowserInteraction);
    form->addRow(tr("Update source:"), sourceLabel);

    if (!result.assetName.isEmpty())
        form->addRow(tr("Package:"), new QLabel(result.assetName, &dlg));

    layout->addLayout(form);

    if (!result.releaseNotes.isEmpty())
    {
        auto *notesLabel = new QLabel(tr("Release notes:"), &dlg);
        layout->addWidget(notesLabel);

        auto *notesEdit = new QPlainTextEdit(&dlg);
        notesEdit->setReadOnly(true);
        notesEdit->setPlainText(result.releaseNotes);
        notesEdit->setMaximumHeight(200);
        layout->addWidget(notesEdit);
    }
    else if (result.sourceKind == UpdateSourceKind::TagFallback)
    {
        auto *tagNote = new QLabel(
            tr("Detected from repository tag %1 (no published release notes yet).").arg(result.latestTag),
            &dlg);
        tagNote->setWordWrap(true);
        layout->addWidget(tagNote);
    }

    auto *buttonBox = new QDialogButtonBox(&dlg);
    QPushButton *downloadBtn = nullptr;
    QPushButton *releasePageBtn = nullptr;

    if (!result.downloadUrl.isEmpty())
    {
        downloadBtn = buttonBox->addButton(tr("Download"), QDialogButtonBox::AcceptRole);
        releasePageBtn = buttonBox->addButton(tr("Release Page"), QDialogButtonBox::ActionRole);
    }
    else
    {
        releasePageBtn = buttonBox->addButton(tr("Open Release Page"), QDialogButtonBox::AcceptRole);
    }
    buttonBox->addButton(QDialogButtonBox::Close);

    connect(buttonBox, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (downloadBtn)
    {
        connect(downloadBtn, &QPushButton::clicked, &dlg, [&dlg, &result]() {
            openSafeWebUrl(result.downloadUrl);
            dlg.accept();
        });
    }
    if (releasePageBtn)
    {
        connect(releasePageBtn, &QPushButton::clicked, &dlg, [&dlg, &result]() {
            openSafeWebUrl(result.releasePageUrl);
            dlg.accept();
        });
    }

    layout->addWidget(buttonBox);
    dlg.exec();
}

void MainWindow::startMeasurement()
{
    if (!_hasConfirmedSetup)
    {
        if (showSetupDialog())
        {
            backend().clearTrace();
            backend().startMeasurement();
        }
    }
    else
    {
        if (settings.value("ui/clearTraceOnStart", true).toBool())
            backend().clearTrace();
        backend().startMeasurement();
    }
}

void MainWindow::stopMeasurement()
{
    backend().stopMeasurement();
    for (auto *gen : findChildren<TxGeneratorWindow *>())
        gen->stopAll();
}

void MainWindow::saveTraceToFile()
{
    const QString ascFilter = tr("Vector ASC (*.asc)");
    const QString csvFilter = tr("CAN/FD Raw CSV (*.csv)");
    const QString candumpFilter = tr("Linux candump (*.candump)");
    const QString filters(ascFilter + ";;" + csvFilter + ";;" + candumpFilter);
    // The setting keeps the stable (untranslated) filter identifier.
    const QString savedFormat = settings.value("ui/preferredSaveFormat",
                                               "Vector ASC (*.asc)").toString();
    QString defaultFilter = ascFilter;
    if (savedFormat == QLatin1String("CAN/FD Raw CSV (*.csv)"))
        defaultFilter = csvFilter;
    else if (savedFormat == QLatin1String("Linux candump (*.candump)"))
        defaultFilter = candumpFilter;

    QFileDialog fileDialog(nullptr, tr("Save Trace to file"), QDir::currentPath(), filters);
    fileDialog.setAcceptMode(QFileDialog::AcceptSave);
    fileDialog.setOption(QFileDialog::DontConfirmOverwrite, false);
    fileDialog.selectNameFilter(defaultFilter);
    if (!fileDialog.exec())
        return;

    QString filename = fileDialog.selectedFiles().at(0);

    // If the user typed a name without extension, derive it from the selected filter.
    if (!filename.contains('.'))
    {
        QRegularExpression extRe("\\*(\\.\\w+)");
        QRegularExpressionMatch match = extRe.match(fileDialog.selectedNameFilter());
        filename += match.hasMatch() ? match.captured(1) : ".asc";
    }

    QFile file(filename);
    if (!file.open(QIODevice::ReadWrite | QIODevice::Truncate))
    {
        QMessageBox::warning(this, tr("Error"), tr("Cannot open file for writing."));
        return;
    }

    // Unrecognised extensions fall back to ASC, matching the dialog's default
    // filter. The scripting API shares this mapping but reports an error instead
    // of guessing (see cangaroo.save_trace).
    const TraceFileFormat format =
        traceFormatFromPath(filename).value_or(TraceFileFormat::VectorAsc);
    backend().getTrace()->save(file, format);

    file.close();
}

void MainWindow::on_action_TraceClear_triggered()
{
    backend().clearTrace();
    backend().clearLog();
}

void MainWindow::on_action_WorkspaceSave_triggered()
{
    saveWorkspace();
}

void MainWindow::on_action_WorkspaceSaveAs_triggered()
{
    saveWorkspaceAs();
}

void MainWindow::on_action_WorkspaceOpen_triggered()
{
    loadWorkspace();
}

void MainWindow::on_action_WorkspaceNew_triggered()
{
    newWorkspace();
}

void MainWindow::switchLanguage(QAction *action)
{
    const QString locale = action->data().toString();

    if (!Translation::apply(locale))
    {
        QMessageBox::warning(
            this, tr("Language"),
            tr("Could not load the translation for %1. The UI language was not changed.")
                .arg(action->text()));
        // Keep the menu consistent with the language that is really active.
        for (QAction *other : m_languageActionGroup->actions())
            other->setChecked(other->data().toString() == Translation::currentLocale());
        return;
    }

    settings.setValue("ui/language", locale);
}

void MainWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::LanguageChange)
    {
        ui->retranslateUi(this);
        retranslateCustomUi();
        retranslateTabAndDockTitles();
        updateRecordingStatus();
        updateTriggerStatus();
        setWorkspaceModified(_workspaceModified);
    }

    QMainWindow::changeEvent(event);
}

void MainWindow::retranslateCustomUi()
{
    if (_actionStandaloneGraph)
        _actionStandaloneGraph->setText(tr("Standalone Graph"));
    if (_actionMotorView)
        _actionMotorView->setText(tr("Motor View"));
    if (_actionCloseTab)
        _actionCloseTab->setText(tr("Close Tab"));
    if (_actionExportFull)
    {
        _actionExportFull->setText(tr("&Export Trace Buffer..."));
        _actionExportFull->setToolTip(tr("Save a snapshot of the current in-memory Trace buffer to a file"));
    }
    if (_actionImportFull)
    {
        _actionImportFull->setText(tr("&Import Trace File..."));
        _actionImportFull->setToolTip(tr("Load a saved CAN/FD trace file into the Trace view"));
    }

    if (m_recentFilesMenu)
    {
        m_recentFilesMenu->setTitle(tr("Open Recent"));
        updateRecentFilesMenu(); // rebuilds the "Clear Recent Files" action in the new language
    }

    if (_btnOpenGraph)
    {
        _btnOpenGraph->setText(tr("Graph"));
        _btnOpenGraph->setToolTip(tr("Open Standalone Graph Window (Ctrl+Shift+B)"));
    }

    if (_actionRecord)
    {
        _actionRecord->setText(tr("&Record Live to File"));
        _actionRecord->setIconText(tr("Record"));
        _actionRecord->setToolTip(tr("Write incoming frames directly to file without the in-memory limit (Ctrl+R)"));
    }
    if (_actionRecordOptions)
        _actionRecordOptions->setText(tr("Recording &Settings..."));
    if (_actionOpenFolder)
        _actionOpenFolder->setText(tr("Open Recording &Folder"));

    if (_actionTriggerCapture)
    {
        _actionTriggerCapture->setText(tr("&Trigger Capture..."));
        _actionTriggerCapture->setToolTip(tr("Save frames before and after a trigger condition fires"));
    }
    if (_btnTriggerCapture)
    {
        _btnTriggerCapture->setText(tr("Trigger"));
        _btnTriggerCapture->setToolTip(tr("Save frames before and after a trigger condition fires"));
    }

    if (_btnBannerRebind)
        _btnBannerRebind->setText(tr("Rebind && Resume"));
    if (_btnBannerDismiss)
        _btnBannerDismiss->setText(tr("Dismiss"));
    updateDisconnectBannerText();

    if (m_languageActionGroup)
    {
        for (QAction *languageAction : m_languageActionGroup->actions())
        {
            languageAction->setText(languageAction->data().toString() == QLatin1String("zh_cn")
                                        ? tr("Chinese")
                                        : tr("English"));
        }
    }

    for (GraphWindow *graph : std::as_const(_standaloneGraphWindows))
    {
        if (graph)
            graph->setWindowTitle(tr("Standalone Graph"));
    }
}

void MainWindow::retranslateTabAndDockTitles()
{
    for (int i = 0; i < ui->mainTabs->count(); ++i)
    {
        QWidget *page = ui->mainTabs->widget(i);
        if (!page)
            continue;
        const QString source = page->property("i18nTitleSource").toString();
        if (!source.isEmpty())
            ui->mainTabs->setTabText(i, tr(qPrintable(source)));
    }

    // Docks may be floating (reparented to a top-level window), so walk all
    // widgets instead of only the docks that still resolve as children.
    const QList<QWidget *> allWidgets = QApplication::allWidgets();
    for (QWidget *widget : allWidgets)
    {
        auto *dock = qobject_cast<QDockWidget *>(widget);
        if (!dock)
            continue;
        const QString source = dock->property("i18nTitleSource").toString();
        if (!source.isEmpty())
            dock->setWindowTitle(tr(qPrintable(source)));
    }
}

void MainWindow::createLanguageMenu()
{
    struct LangEntry { const char *label; const char *locale; };
    static constexpr LangEntry langs[] = {
        { QT_TR_NOOP("English"), "en_US" },
        { QT_TR_NOOP("Chinese"), "zh_cn" },
    };

    m_languageActionGroup = new QActionGroup(this);
    connect(m_languageActionGroup, &QActionGroup::triggered, this, &MainWindow::switchLanguage);

    const QString savedLocale = Translation::savedLocale();

    for (const auto &lang : langs)
    {
        auto *action = new QAction(tr(lang.label), this);
        action->setCheckable(true);
        action->setData(QLatin1String(lang.locale));
        m_languageActionGroup->addAction(action);

        if (QLatin1String(lang.locale) == savedLocale)
            action->setChecked(true);
    }
}

void MainWindow::exportFullTrace()
{
    BusTrace *trace = backend().getTrace();
    if (!trace || trace->size() == 0) {
        QMessageBox::information(this, tr("Export Trace Buffer"), tr("Current trace buffer is empty."));
        return;
    }
    if (trace->hasPruned()) {
        QMessageBox::warning(
            this,
            tr("Trace Buffer Was Pruned"),
            tr("The in-memory trace exceeded %1 frames and older frames were pruned.\n"
               "For lossless long recordings, enable Record Live to File (Ctrl+R) before measurement.")
                .arg(trace->maxSize()));
    }
    saveTraceToFile();
}

void MainWindow::importFullTrace()
{
    const QString filename = QFileDialog::getOpenFileName(
        this,
        tr("Import Trace File"),
        QDir::currentPath(),
        tr("All Supported (*.asc *.candump *.csv);;"
           "Vector ASC (*.asc);;"
           "CAN/FD Raw CSV (*.csv);;"
           "Linux candump (*.candump);;"
           "All Files (*)"));
    if (filename.isEmpty()) {
        return;
    }

    QApplication::setOverrideCursor(Qt::WaitCursor);
    TraceReadResult result = TraceFileReader::readFile(filename);
    QApplication::restoreOverrideCursor();

    if (!result.ok || result.messages.isEmpty()) {
        QMessageBox::critical(this,
                              tr("Import Failed"),
                              result.errorMessage.isEmpty()
                                  ? tr("Failed to parse trace file or file is empty.")
                                  : result.errorMessage);
        return;
    }

    BusTrace *trace = backend().getTrace();
    const int limit = trace->maxSize();
    if (result.messages.size() > limit) {
        QMessageBox box(this);
        box.setIcon(QMessageBox::Warning);
        box.setWindowTitle(tr("Large Trace File"));
        box.setText(tr("This file contains %1 frames, exceeding the in-memory Trace limit (%2).")
                        .arg(result.messages.size())
                        .arg(limit));
        box.setInformativeText(tr("Choose how to handle this large trace:"));
        QPushButton *splitBtn = box.addButton(tr("Split & Save Files..."), QMessageBox::AcceptRole);
        QPushButton *replayBtn = box.addButton(tr("Open in Replay Window"), QMessageBox::ActionRole);
        QPushButton *truncBtn = box.addButton(tr("Load First %1 Frames").arg(limit), QMessageBox::ActionRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();

        if (box.clickedButton() == splitBtn) {
            bool ok = false;
            const int chunkSize = QInputDialog::getInt(
                this,
                tr("Split Trace by Frame Count"),
                tr("Maximum frames per output file:"),
                limit,
                100,
                5000000,
                10000,
                &ok);
            if (!ok) return;

            const QString basePath = QFileDialog::getSaveFileName(
                this,
                tr("Save Split Trace Files"),
                filename,
                tr("CAN/FD Raw CSV (*.csv);;Vector ASC (*.asc);;Linux candump (*.candump)"));
            if (basePath.isEmpty()) return;

            const auto fmt = traceFormatFromPath(basePath).value_or(TraceFileFormat::Csv);
            const QFileInfo fi(basePath);
            QStringList written;
            QString err;
            const bool splitOk = TraceFileReader::writeSplitFiles(
                result,
                fi.absolutePath(),
                fi.completeBaseName(),
                fmt,
                chunkSize,
                &written,
                &err);
            if (!splitOk || written.isEmpty()) {
                QMessageBox::critical(this, tr("Split Save Failed"), err.isEmpty() ? tr("No files written.") : err);
            } else {
                QMessageBox::information(this,
                                         tr("Split Save Complete"),
                                         tr("Saved %1 split file(s) starting at:\n%2").arg(written.size()).arg(written.first()));
            }
            return;
        }
        if (box.clickedButton() == replayBtn) {
            if (QMainWindow *tab = currentTab()) {
                if (auto *rw = tab->findChild<ReplayWindow *>()) {
                    rw->loadTraceFile(filename);
                    if (auto *dock = qobject_cast<QDockWidget *>(rw->parentWidget())) {
                        dock->show();
                        dock->raise();
                    }
                    return;
                }
            }
            if (QDockWidget *dock = addReplayWidget()) {
                if (auto *rw = qobject_cast<ReplayWindow *>(dock->widget())) {
                    rw->loadTraceFile(filename);
                }
            }
            return;
        }
        if (box.clickedButton() != truncBtn) {
            return;
        }
    }

    trace->loadMessages(result.messages, true);
    statusBar()->showMessage(
        tr("Imported %1 frames from %2")
            .arg(qMin(static_cast<int>(result.messages.size()), limit))
            .arg(QFileInfo(filename).fileName()),
        6000);
}

void MainWindow::showSettingsDialog()
{
    SettingsDialog dlg(settings, m_languageActionGroup, this);

    if (dlg.exec() != QDialog::Accepted)
        return;

    // Apply theme mode.
    const QString newThemeMode = dlg.selectedThemeMode();
    const QString currentThemeMode = settings.value(QStringLiteral("ui/themeMode"),
                                                    QStringLiteral("light")).toString();
    if (newThemeMode != currentThemeMode)
    {
        settings.setValue(QStringLiteral("ui/themeMode"), newThemeMode);
        applyCurrentTheme();
    }

    // Apply language.
    const QString newLocale = dlg.selectedLanguage();
    const QString currentLocale = settings.value("ui/language", "en_US").toString();
    if (newLocale != currentLocale)
    {
        for (QAction *action : m_languageActionGroup->actions())
        {
            if (action->data().toString() == newLocale)
            {
                action->setChecked(true);
                switchLanguage(action);
                break;
            }
        }
    }

    // Apply font size.
    const int newFontSize = dlg.selectedFontSize();
    if (newFontSize != QApplication::font().pointSize())
    {
        applyFontSize(newFontSize);
        settings.setValue("ui/fontSize", newFontSize);
    }

    // Apply restore window setting.
    ui->actionRestore_Window->setChecked(dlg.restoreWindowEnabled());
    settings.setValue("ui/restoreWindowGeometry", dlg.restoreWindowEnabled());

    // Apply clear trace on start setting.
    settings.setValue("ui/clearTraceOnStart", dlg.clearTraceOnStart());

    // Apply skip-save-prompt setting.
    settings.setValue("ui/skipSaveWorkspacePrompt", dlg.skipSaveWorkspacePrompt());

    // Apply preferred save format.
    settings.setValue("ui/preferredSaveFormat", dlg.preferredSaveFormat());

    // Apply trace window defaults.
    settings.setValue("tracewindow/defaultViewMode",      dlg.defaultTraceViewMode());
    settings.setValue("tracewindow/defaultTimestampMode", dlg.defaultTimestampMode());

    // Apply Data column display mode (hex/ASCII) -- takes effect immediately
    // on already-open trace windows, not just new ones.
    settings.setValue("tracewindow/dataAsciiMode", dlg.dataAsciiModeEnabled());
    backend().notifyDisplayConfigChanged();

    // Apply trace size limit.
    settings.setValue("trace/maxSize", dlg.maxTraceSize());
    backend().getTrace()->setMaxSize(dlg.maxTraceSize());
}

void MainWindow::applyFontSize(int pointSize)
{
    QFont font = QApplication::font();
    font.setPointSize(pointSize);
    QApplication::setFont(font);

    for (QWidget *w : QApplication::allWidgets())
    {
        QFont wf = w->font();
        wf.setPointSize(pointSize);
        w->setFont(wf);
    }
}
