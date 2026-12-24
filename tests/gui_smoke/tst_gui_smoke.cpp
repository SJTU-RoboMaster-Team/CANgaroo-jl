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

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QFile>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStyleFactory>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QToolButton>
#include <QTreeView>

#include "mainwindow.h"
#include "core/Backend.h"
#include "core/BusMessage.h"
#include "core/BusTrace.h"
#include "core/ThemeManager.h"
#include "core/TraceFileFormat.h"
#include "core/TraceFileReader.h"
#include "helpers/appfonts.h"
#include "helpers/translation.h"
#include "window/GraphWindow/GraphWindow.h"
#include "window/GraphWindow/TimeSeriesVisualization.h"
#include "window/HelpDialog/HelpDialog.h"
#include "window/MotorView/MotorConfigDialog.h"
#include "window/RecordingDialog/RecordingDialog.h"
#include "window/TraceWindow/TraceWindow.h"
#include "window/TriggerCaptureDialog/TriggerCaptureDialog.h"
#include "window/TxGeneratorWindow/TxGeneratorWindow.h"

namespace {

BusMessage makeSampleDjiFrame(uint32_t canId, uint16_t angle, int16_t rpm, int16_t current, uint8_t temp)
{
    BusMessage msg(canId);
    msg.setLength(8);
    msg.setRX(true);
    msg.setTimestamp(1700000000, 125000);
    msg.setByte(0, static_cast<uint8_t>((angle >> 8) & 0xFF));
    msg.setByte(1, static_cast<uint8_t>(angle & 0xFF));
    msg.setByte(2, static_cast<uint8_t>((rpm >> 8) & 0xFF));
    msg.setByte(3, static_cast<uint8_t>(rpm & 0xFF));
    msg.setByte(4, static_cast<uint8_t>((current >> 8) & 0xFF));
    msg.setByte(5, static_cast<uint8_t>(current & 0xFF));
    msg.setByte(6, temp);
    msg.setByte(7, 0);
    return msg;
}

BusMessage makeSampleCanFdFrame(uint32_t canId)
{
    BusMessage msg(canId);
    msg.setFD(true);
    msg.setBRS(true);
    msg.setLength(16);
    msg.setRX(true);
    msg.setTimestamp(1700000000, 250000);
    for (uint8_t i = 0; i < 16; ++i) {
        msg.setByte(i, static_cast<uint8_t>(0xA0 + i));
    }
    return msg;
}

} // namespace

class GuiSmokeTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir _tempDir;
    std::unique_ptr<MainWindow> _window;

private slots:
    void initTestCase()
    {
        QVERIFY(_tempDir.isValid());
        QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
        QCoreApplication::setOrganizationName(QStringLiteral("CANgarooTest"));
        QCoreApplication::setApplicationName(QStringLiteral("CANgarooGuiSmoke"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, _tempDir.path());

        AppFonts::install();
        QVERIFY(Translation::apply(QStringLiteral("en_US")));

        _window = std::make_unique<MainWindow>();
        _window->show();
        QCoreApplication::processEvents();
    }

    void cleanupTestCase()
    {
        Backend::instance().getTrace()->clear();
        _window.reset();
    }

    void coldStartDefaultWorkspace()
    {
        QVERIFY(_window != nullptr);
        QVERIFY(_window->windowTitle().contains(QStringLiteral(VERSION_STRING)));

        auto *tabs = _window->findChild<QTabWidget *>();
        QVERIFY(tabs != nullptr);
        QVERIFY(tabs->count() >= 1);

        auto *traceWin = _window->findChild<TraceWindow *>();
        QVERIFY(traceWin != nullptr);
    }

    void traceReceiveAndExportImportRoundtrip()
    {
        BusTrace *trace = Backend::instance().getTrace();
        QVERIFY(trace != nullptr);
        trace->clear();

        trace->enqueueMessage(makeSampleDjiFrame(0x201, 4096, 1200, 350, 42), true);
        trace->enqueueMessage(makeSampleCanFdFrame(0x301), false);
        QTest::qWait(150);

        QCOMPARE(trace->size(), 2ul);

        auto *traceWin = _window->findChild<TraceWindow *>();
        QVERIFY(traceWin != nullptr);
        auto *tree = traceWin->findChild<QTreeView *>();
        QVERIFY(tree != nullptr);
        QVERIFY(tree->model() != nullptr);
        QVERIFY(tree->model()->rowCount() >= 2);

        const QString csvPath = _tempDir.filePath(QStringLiteral("captured_trace.csv"));
        {
            QFile outFile(csvPath);
            QVERIFY(outFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
            trace->save(outFile, TraceFileFormat::Csv);
        }

        const TraceReadResult loaded = TraceFileReader::readFile(csvPath);
        QVERIFY2(loaded.ok, qPrintable(loaded.errorMessage));
        QCOMPARE(loaded.messages.size(), 2);
        QCOMPARE(loaded.messages[0].getId(), 0x201u);
        QCOMPARE(loaded.messages[1].getId(), 0x301u);
        QVERIFY(loaded.messages[1].isFD());
        QCOMPARE(loaded.messages[1].getLength(), static_cast<uint8_t>(16));
        QCOMPARE(loaded.messages[1].getByte(15), static_cast<uint8_t>(0xAF));

        trace->loadMessages(loaded.messages, true);
        QTest::qWait(80);
        QCOMPARE(trace->size(), 2ul);
    }

    void openCoreViewsWithLiveFrames()
    {
        QVERIFY(_window->addGraphWidget() != nullptr);
        QVERIFY(_window->addMotorWidget() != nullptr);
        QVERIFY(_window->addRawTxWidget() != nullptr);
        QVERIFY(_window->addTxGeneratorWidget() != nullptr);
        QVERIFY(_window->addReplayWidget() != nullptr);

        // Regression: floating a dock must keep Qt's native QDockWidget flags
        // instead of mutating windowFlags via deferred singleShot(0) mid-drag.
        auto *statusDock = _window->findChild<QDockWidget *>(QStringLiteral("dock_status"));
        QVERIFY(statusDock != nullptr);
        statusDock->setFloating(true);
        const Qt::WindowFlags floatFlags = statusDock->windowFlags();
        QTest::qWait(40);
        QVERIFY(statusDock->isFloating());
        QCOMPARE(statusDock->windowFlags(), floatFlags);
        statusDock->setFloating(false);
        QTest::qWait(20);
        QVERIFY(!statusDock->isFloating());

        _window->showUserGuide();
        auto *helpDlg = _window->findChild<HelpDialog *>();
        QVERIFY(helpDlg != nullptr);
        helpDlg->close();

        // Feed live motor frames while all views are open to ensure refresh timers stay healthy.
        BusTrace *trace = Backend::instance().getTrace();
        trace->enqueueMessage(makeSampleDjiFrame(0x202, 2048, -600, 120, 38), false);
        QTest::qWait(120);
        QVERIFY(trace->size() >= 1ul);
    }

    void workspaceSaveAndReload()
    {
        const QString wsPath = _tempDir.filePath(QStringLiteral("session.cangaroo"));
        QVERIFY(_window->saveWorkspaceToFile(wsPath));
        QVERIFY(QFile::exists(wsPath));

        auto *tabs = _window->findChild<QTabWidget *>();
        QVERIFY(tabs != nullptr);
        const int savedTabs = tabs->count();
        const int savedDocks = _window->findChildren<QDockWidget *>().size();
        QVERIFY(savedDocks >= 4);

        _window->loadWorkspaceFromFile(wsPath);
        QCoreApplication::processEvents();

        QCOMPARE(tabs->count(), savedTabs);
        QVERIFY(_window->findChildren<QDockWidget *>().size() >= 4);
    }

    void themeAndLanguageSwitch()
    {
        ThemeManager::instance().applyTheme(ThemeManager::Dark);
        QCoreApplication::processEvents();
        QCOMPARE(ThemeManager::instance().currentTheme(), ThemeManager::Dark);

        QVERIFY(Translation::apply(QStringLiteral("zh_cn")));
        QCoreApplication::processEvents();
        QCOMPARE(Translation::currentLocale(), QStringLiteral("zh_cn"));

        ThemeManager::instance().applyTheme(ThemeManager::Light);
        QVERIFY(Translation::apply(QStringLiteral("en_US")));
        QCoreApplication::processEvents();
        QCOMPARE(ThemeManager::instance().currentTheme(), ThemeManager::Light);
    }

    void graphLayoutExprHintsAndPruneRecovery()
    {
        // Poison saved tab width to simulate a previously wide/mis-sized panel.
        QSettings settings;
        settings.setValue(QStringLiteral("GraphWindow/tabWidgetWidth"), 850);

        auto gw = std::make_unique<GraphWindow>(nullptr, Backend::instance());
        gw->resize(1000, 700);
        gw->show();
        QTest::qWait(60);

        auto *splitter = gw->findChild<QSplitter *>(QStringLiteral("verticalMainSplitter"));
        QVERIFY(splitter != nullptr);
        const QList<int> sizes = splitter->sizes();
        QCOMPARE(sizes.size(), 2);
        QVERIFY2(sizes[0] >= 550, qPrintable(QStringLiteral("Chart pane crushed: %1 vs %2").arg(sizes[0]).arg(sizes[1])));

        // Verify quick expression hint chip inserts into the expression formula input.
        QToolButton *chipBtn = nullptr;
        for (QToolButton *btn : gw->findChildren<QToolButton *>()) {
            if (btn->text() == QLatin1String("i16be(0)")) {
                chipBtn = btn;
                break;
            }
        }
        QVERIFY(chipBtn != nullptr);
        QLineEdit *exprEdit = nullptr;
        QLineEdit *idEdit = nullptr;
        QPushButton *addBtn = nullptr;
        for (QLineEdit *le : gw->findChildren<QLineEdit *>()) {
            if (le->placeholderText().contains(QLatin1String("f32(0)"))) exprEdit = le;
            if (le->placeholderText() == QLatin1String("0x201")) idEdit = le;
        }
        for (QPushButton *pb : gw->findChildren<QPushButton *>()) {
            if (pb->text() == QLatin1String("Add")) addBtn = pb;
        }
        QVERIFY(exprEdit != nullptr);
        QVERIFY(idEdit != nullptr);
        QVERIFY(addBtn != nullptr);

        idEdit->setText(QStringLiteral("0x201"));
        chipBtn->click();
        QCOMPARE(exprEdit->text(), QStringLiteral("i16be(0)"));
        exprEdit->setText(QStringLiteral("i16be(2)"));
        addBtn->click();
        QTest::qWait(60);

        // Trigger BusTrace pruning and verify GraphWindow continues decoding frames after prune.
        BusTrace *trace = Backend::instance().getTrace();
        const int origMax = trace->maxSize();
        trace->clear();
        trace->setMaxSize(100);

        auto feedBatch = [&](int startIdx, int count, int16_t rpm) {
            for (int i = 0; i < count; ++i) {
                BusMessage m = makeSampleDjiFrame(0x201, 1000, rpm, 10, 30);
                m.setTimestamp(1700000000.0 + (startIdx + i) * 0.005);
                trace->enqueueMessage(m, i + 1 < count);
            }
            QTest::qWait(120);
        };

        feedBatch(0, 120, 100);   // triggers first prune (> 100 -> ~90)
        feedBatch(120, 40, 250);  // post-prune frames (previously stalled forever!)

        auto *tsv = gw->findChild<TimeSeriesVisualization *>();
        QVERIFY(tsv != nullptr);
        const auto seriesMap = tsv->seriesMap();
        QVERIFY(!seriesMap.isEmpty());
        const QList<QPointF> pts = seriesMap.first()->points();
        QVERIFY(!pts.isEmpty());
        QCOMPARE(pts.last().y(), 250.0);

        trace->setMaxSize(origMax);
        trace->clear();
    }

    void motorConfigDialogHintsMatchProtocol()
    {
        for (const QString &locale : {QStringLiteral("en_US"), QStringLiteral("zh_cn")}) {
            QVERIFY(Translation::apply(locale));
            QCoreApplication::processEvents();

            MotorConfigDialog dlg(MotorConfig{});
            auto *modelCombo = dlg.findChild<QComboBox *>();
            QVERIFY(modelCombo != nullptr);

            auto collectHints = [&dlg]() {
                QStringList parts;
                for (QLabel *lbl : dlg.findChildren<QLabel *>()) {
                    parts.append(lbl->text());
                }
                return parts.join(QLatin1Char('\n'));
            };

            const int gm6020Idx = modelCombo->findData(static_cast<int>(MotorModel::DjiGM6020));
            QVERIFY(gm6020Idx >= 0);
            modelCombo->setCurrentIndex(gm6020Idx);
            const QString gmHint = collectHints();
            QVERIFY2(gmHint.contains(QLatin1String("0x205")) && gmHint.contains(QLatin1String("0x20B")),
                     qPrintable(locale + QStringLiteral(" GM6020 hint: ") + gmHint));
            QVERIFY2(gmHint.contains(QLatin1String("0x204")),
                     qPrintable(locale + QStringLiteral(" GM6020 hint missing 0x204: ") + gmHint));
            QVERIFY2(!gmHint.contains(QLatin1String("0x200")),
                     qPrintable(locale + QStringLiteral(" GM6020 hint wrongly mentions 0x200: ") + gmHint));

            const int m3508Idx = modelCombo->findData(static_cast<int>(MotorModel::DjiM3508));
            QVERIFY(m3508Idx >= 0);
            modelCombo->setCurrentIndex(m3508Idx);
            const QString m3508Hint = collectHints();
            QVERIFY2(m3508Hint.contains(QLatin1String("0x201")) && m3508Hint.contains(QLatin1String("0x208"))
                         && m3508Hint.contains(QLatin1String("0x200")),
                     qPrintable(locale + QStringLiteral(" M3508 hint: ") + m3508Hint));
        }

        QVERIFY(Translation::apply(QStringLiteral("en_US")));
        QCoreApplication::processEvents();
    }

    void helpDialogBilingualParityAndTerminology()
    {
        auto readTopics = [](const QString &locale) -> QStringList {
            QStringList texts;
            if (!Translation::apply(locale))
                return texts;
            QCoreApplication::processEvents();

            HelpDialog dlg;
            auto *list = dlg.findChild<QListWidget *>();
            auto *browser = dlg.findChild<QTextBrowser *>();
            if (!list || !browser)
                return texts;

            for (int i = 0; i < list->count(); ++i) {
                dlg.selectTopic(i);
                texts.append(browser->toPlainText());
            }
            return texts;
        };

        const QStringList enTopics = readTopics(QStringLiteral("en_US"));
        const QStringList zhTopics = readTopics(QStringLiteral("zh_cn"));
        QCOMPARE(enTopics.size(), 8);
        QCOMPARE(zhTopics.size(), enTopics.size());
        for (int i = 0; i < enTopics.size(); ++i) {
            QVERIFY(!enTopics[i].trimmed().isEmpty());
            QVERIFY(!zhTopics[i].trimmed().isEmpty());
        }

        const QString enAll = enTopics.join(QLatin1Char('\n'));
        const QString zhAll = zhTopics.join(QLatin1Char('\n'));

        QVERIFY2(enAll.contains(QLatin1String("Settings")) && enAll.contains(QLatin1String("Language")),
                 "English guide should explain how to switch language");
        QVERIFY2(enAll.contains(QLatin1String("without a .dbc")),
                 "English guide should mention plotting/triggers work without a .dbc");
        QVERIFY2(enAll.contains(QLatin1String("One-shot")) && enAll.contains(QLatin1String("Cooldown")),
                 "English guide should document Trigger Capture one-shot and cooldown");
        QVERIFY2(enAll.contains(QLatin1String("Pmax")) && enAll.contains(QLatin1String("Vmax"))
                     && enAll.contains(QLatin1String("Tmax")),
                 "English guide should document Damiao MIT limits");
        QVERIFY2(enTopics[4].contains(QLatin1String("Message View"))
                     && enTopics[4].contains(QLatin1String("Generator View")),
                 "English TX guide should document Generator-to-Message View sync");

        QVERIFY2(zhAll.contains(QLatin1String("Settings")) && zhAll.contains(QLatin1String("Language")),
                 "Chinese guide should include English menu path for switching language");
        QVERIFY2(zhAll.contains(QStringLiteral("工作区")) && zhAll.contains(QStringLiteral("冷却时间")),
                 "Chinese guide should use updated terms 工作区 and 冷却时间");
        QVERIFY2(!zhAll.contains(QStringLiteral("保持时间")),
                 "Chinese guide still contains old term 保持时间");
        QVERIFY2(!zhAll.contains(QStringLiteral("工作空间")),
                 "Chinese guide still contains old term 工作空间");
        QVERIFY2(!zhAll.contains(QStringLiteral("流式落盘")),
                 "Chinese guide still contains jargon 流式落盘");

        QVERIFY(Translation::apply(QStringLiteral("en_US")));
        QCoreApplication::processEvents();
    }

    void chineseTranslationKeyClarity()
    {
        QVERIFY(Translation::apply(QStringLiteral("zh_cn")));
        QCoreApplication::processEvents();

        // HardwareDialog capability names must not mislead users.
        const QString autoRestart = QCoreApplication::translate("HardwareDialog", "Auto restart");
        QVERIFY2(autoRestart.contains(QLatin1String("Bus-Off")) && !autoRestart.contains(QStringLiteral("自动重连")),
                 qPrintable(QStringLiteral("Unexpected Auto restart translation: ") + autoRestart));
        QCOMPARE(QCoreApplication::translate("HardwareDialog", "Triple sampling"),
                 QStringLiteral("三重采样"));

        // TriggerCaptureDialog must use 冷却时间 (not 保持时间) and provide a tooltip on the cooldown spinbox.
        TriggerCaptureDialog trigDlg(TriggerCaptureConfig{}, false);
        QStringList trigLabels;
        for (QLabel *lbl : trigDlg.findChildren<QLabel *>()) {
            trigLabels.append(lbl->text());
        }
        const QString trigText = trigLabels.join(QLatin1Char('\n'));
        QVERIFY2(trigText.contains(QStringLiteral("冷却时间")),
                 qPrintable(QStringLiteral("Missing 冷却时间 in TriggerCaptureDialog: ") + trigText));
        QVERIFY2(!trigText.contains(QStringLiteral("保持时间")),
                 qPrintable(QStringLiteral("Old 保持时间 still in TriggerCaptureDialog: ") + trigText));
        bool hasCooldownTip = false;
        for (QSpinBox *sb : trigDlg.findChildren<QSpinBox *>()) {
            if (sb->suffix().contains(QLatin1String("ms")) && !sb->toolTip().trimmed().isEmpty()) {
                hasCooldownTip = true;
            }
        }
        QVERIFY2(hasCooldownTip, "Cooldown spinbox in TriggerCaptureDialog should have a tooltip");

        // RecordingDialog split label should be natural Chinese.
        RecordingDialog recDlg(RecordingConfig{});
        for (QCheckBox *cb : recDlg.findChildren<QCheckBox *>()) {
            QVERIFY2(!cb->text().contains(QStringLiteral("每隔以下大小开始新文件")),
                     qPrintable(QStringLiteral("Awkward RecordingDialog checkbox: ") + cb->text()));
        }

        // TxGeneratorWindow should not use machine-translated "活动的周期发送".
        TxGeneratorWindow genWin(nullptr, Backend::instance());
        for (QGroupBox *gb : genWin.findChildren<QGroupBox *>()) {
            QVERIFY2(!gb->title().contains(QStringLiteral("活动的周期发送")),
                     qPrintable(QStringLiteral("Awkward TxGeneratorWindow group title: ") + gb->title()));
        }

        // MainWindow menu actions should consistently use 工作区 (not 工作空间).
        bool foundWorkspaceAction = false;
        for (QAction *act : _window->findChildren<QAction *>()) {
            const QString text = act->text();
            if (text.contains(QStringLiteral("工作区"))) {
                foundWorkspaceAction = true;
            }
            QVERIFY2(!text.contains(QStringLiteral("工作空间")),
                     qPrintable(QStringLiteral("Found ununified term 工作空间 in MainWindow action: ") + text));
        }
        QVERIFY(foundWorkspaceAction);

        QVERIFY(Translation::apply(QStringLiteral("en_US")));
        QCoreApplication::processEvents();
    }
};

QTEST_MAIN(GuiSmokeTest)
#include "tst_gui_smoke.moc"
