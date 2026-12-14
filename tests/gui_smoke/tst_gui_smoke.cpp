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

#include <QApplication>
#include <QDockWidget>
#include <QFile>
#include <QSettings>
#include <QStyleFactory>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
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
#include "window/HelpDialog/HelpDialog.h"
#include "window/TraceWindow/TraceWindow.h"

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
};

QTEST_MAIN(GuiSmokeTest)
#include "tst_gui_smoke.moc"
