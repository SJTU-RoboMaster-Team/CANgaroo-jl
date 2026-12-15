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

#include "CanExpressionHelper.h"

#include <QAbstractItemView>
#include <QCompleter>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QStringListModel>
#include <QToolButton>
#include <QWidget>

#include "core/ThemeManager.h"
#include "helpers/appfonts.h"

namespace {

constexpr int kQuickChipsPerRow = 4;

struct CompletionSpec {
    const char *text;
    int selectStart;
    int selectLen;
};

constexpr CompletionSpec kCompletions[] = {
    {"u8(0)", 3, 1},
    {"i8(0)", 3, 1},
    {"u16(0)", 4, 1},
    {"u16le(0)", 6, 1},
    {"u16be(0)", 6, 1},
    {"i16(0)", 4, 1},
    {"i16le(0)", 6, 1},
    {"i16be(0)", 6, 1},
    {"u32(0)", 4, 1},
    {"u32le(0)", 6, 1},
    {"u32be(0)", 6, 1},
    {"i32(0)", 4, 1},
    {"i32le(0)", 6, 1},
    {"i32be(0)", 6, 1},
    {"f32(0)", 4, 1},
    {"f32le(0)", 6, 1},
    {"f32be(0)", 6, 1},
    {"f64(0)", 4, 1},
    {"f64le(0)", 6, 1},
    {"f64be(0)", 6, 1},
    {"b[0]", 2, 1},
    {"bit(0, 0)", 4, 1},
    {"bits(0, 8)", 5, 1},
    {"sbits(0, 8)", 6, 1},
    {"dlc", -1, 0},
    {"pi", -1, 0},
    {"abs()", 4, 0},
    {"min(, )", 4, 0},
    {"max(, )", 4, 0},
    {"clamp(, , )", 6, 0},
    {"rad2deg()", 8, 0},
    {"deg2rad()", 8, 0},
};

} // namespace

CanExpressionHelper::CanExpressionHelper(QLineEdit *edit, QWidget *parent)
    : QObject(parent ? parent : static_cast<QObject *>(edit))
    , _edit(edit)
{
    QWidget *widgetParent = parent ? parent : (edit ? edit->parentWidget() : nullptr);

    _helpBtn = new QToolButton(widgetParent);
    _helpBtn->setText(QStringLiteral("?"));
    _helpBtn->setFixedSize(24, 24);
    _helpBtn->setCursor(Qt::PointingHandCursor);
    _helpBtn->setAutoRaise(false);
    connect(_helpBtn, &QToolButton::clicked, this, &CanExpressionHelper::onHelpButtonClicked);

    _quickBar = new QWidget(widgetParent);
    auto *grid = new QGridLayout(_quickBar);
    grid->setContentsMargins(0, 2, 0, 0);
    grid->setHorizontalSpacing(4);
    grid->setVerticalSpacing(3);

    static constexpr QuickChipSpec kChips[] = {
        {"i16be(0)", "i16be(0)",   6, 1, QT_TR_NOOP("Signed 16-bit big-endian at byte offset")},
        {"i16(0)",   "i16(0)",     4, 1, QT_TR_NOOP("Signed 16-bit little-endian at byte offset")},
        {"u16(0)",   "u16(0)",     4, 1, QT_TR_NOOP("Unsigned 16-bit little-endian at byte offset")},
        {"f32(0)",   "f32(0)",     4, 1, QT_TR_NOOP("IEEE-754 32-bit float (little-endian)")},
        {"b[0]",     "b[0]",       2, 1, QT_TR_NOOP("Raw unsigned byte at offset 0..63")},
        {"bit()",    "bit(0, 0)",  4, 1, QT_TR_NOOP("Single bit: bit(byteOffset, bitIndex 0..7)")},
        {"bits()",   "bits(0, 8)", 5, 1, QT_TR_NOOP("Unsigned bitfield: bits(startBit, length)")},
        {"rad2deg",  "rad2deg()",  8, 0, QT_TR_NOOP("Convert radians to degrees")},
    };

    const QFont chipFont = AppFonts::monoFont(8.0);
    for (int i = 0; i < static_cast<int>(std::size(kChips)); ++i) {
        const auto &spec = kChips[i];
        auto *btn = new QToolButton(_quickBar);
        btn->setText(QLatin1String(spec.label));
        btn->setFont(chipFont);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        btn->setMinimumWidth(0);
        btn->setProperty("exprTipKey", QString::fromLatin1(spec.tipEn));
        connect(btn, &QToolButton::clicked, this, [this, spec]() {
            insertSnippet(QLatin1String(spec.snippet), spec.selectStart, spec.selectLen, false);
        });
        grid->addWidget(btn, i / kQuickChipsPerRow, i % kQuickChipsPerRow);
        _chipButtons.append(btn);
    }

    QStringList words;
    words.reserve(static_cast<int>(std::size(kCompletions)));
    for (const auto &c : kCompletions) {
        words.append(QLatin1String(c.text));
    }
    _completer = new QCompleter(new QStringListModel(words, this), this);
    _completer->setCaseSensitivity(Qt::CaseInsensitive);
    _completer->setCompletionMode(QCompleter::PopupCompletion);
    if (_edit) {
        _completer->setWidget(_edit);
        _edit->installEventFilter(this);
        connect(_edit, &QLineEdit::textEdited, this, &CanExpressionHelper::onTextEdited);
    }
    connect(_completer, QOverload<const QString &>::of(&QCompleter::activated),
            this, &CanExpressionHelper::onCompletionActivated);

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged,
            this, [this](ThemeManager::Theme) { applyTheme(); });

    retranslateUi();
    applyTheme();
}

bool CanExpressionHelper::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == _edit && _completer && _completer->popup() && _completer->popup()->isVisible()) {
        if (event->type() == QEvent::KeyPress) {
            auto *ke = static_cast<QKeyEvent *>(event);
            switch (ke->key()) {
            case Qt::Key_Enter:
            case Qt::Key_Return:
            case Qt::Key_Tab:
                if (_completer->popup()->currentIndex().isValid()) {
                    onCompletionActivated(_completer->popup()->currentIndex().data().toString());
                    _completer->popup()->hide();
                    return true;
                }
                break;
            case Qt::Key_Escape:
                _completer->popup()->hide();
                return true;
            default:
                break;
            }
        }
    }
    return QObject::eventFilter(watched, event);
}

QString CanExpressionHelper::currentTokenPrefix(int *tokenStartOut) const
{
    if (!_edit) return {};
    const QString text = _edit->text();
    const int cursor = _edit->cursorPosition();
    int start = cursor;
    while (start > 0 && (text[start - 1].isLetterOrNumber() || text[start - 1] == QLatin1Char('_'))) {
        --start;
    }
    if (tokenStartOut) *tokenStartOut = start;
    return text.mid(start, cursor - start);
}

void CanExpressionHelper::onTextEdited(const QString & /*text*/)
{
    if (!_edit || !_completer) return;
    const QString prefix = currentTokenPrefix();
    if (prefix.isEmpty() || !prefix[0].isLetter()) {
        _completer->popup()->hide();
        return;
    }
    _completer->setCompletionPrefix(prefix);
    if (_completer->completionCount() == 0) {
        _completer->popup()->hide();
        return;
    }
    _completer->popup()->setCurrentIndex(_completer->completionModel()->index(0, 0));
    QRect cr = _edit->rect();
    cr.setWidth(std::max(_edit->width(), 180));
    _completer->complete(cr);
}

void CanExpressionHelper::onCompletionActivated(const QString &completion)
{
    if (!_edit) return;
    int start = 0;
    currentTokenPrefix(&start);
    const int cursor = _edit->cursorPosition();
    QString text = _edit->text();
    text.replace(start, cursor - start, completion);
    _edit->setText(text);

    int selStart = -1;
    int selLen = 0;
    for (const auto &c : kCompletions) {
        if (completion == QLatin1String(c.text)) {
            selStart = c.selectStart;
            selLen = c.selectLen;
            break;
        }
    }
    if (selStart >= 0) {
        _edit->setSelection(start + selStart, selLen);
    } else {
        _edit->setCursorPosition(start + completion.size());
    }
    _edit->setFocus();
}

void CanExpressionHelper::insertSnippet(const QString &snippet, int selectStart, int selectLen, bool replaceAll)
{
    if (!_edit) return;
    if (replaceAll) {
        _edit->setText(snippet);
        if (selectStart >= 0) {
            _edit->setSelection(selectStart, selectLen);
        } else {
            _edit->setCursorPosition(snippet.size());
        }
        _edit->setFocus();
        return;
    }

    const int insertPos = _edit->hasSelectedText() ? _edit->selectionStart() : _edit->cursorPosition();
    _edit->insert(snippet);
    if (selectStart >= 0) {
        _edit->setSelection(insertPos + selectStart, selectLen);
    } else {
        _edit->setCursorPosition(insertPos + snippet.size());
    }
    _edit->setFocus();
}

void CanExpressionHelper::onHelpButtonClicked()
{
    if (!_helpMenu) {
        rebuildHelpMenu();
    }
    if (_helpMenu && _helpBtn) {
        _helpMenu->popup(_helpBtn->mapToGlobal(QPoint(0, _helpBtn->height())));
    }
}

void CanExpressionHelper::rebuildHelpMenu()
{
    if (!_helpBtn) return;
    if (_helpMenu) {
        _helpMenu->clear();
    } else {
        _helpMenu = new QMenu(_helpBtn);
    }

    auto addInsert = [this](QMenu *menu, const QString &label, const QString &snippet,
                            int selStart, int selLen, bool replaceAll = false) {
        QAction *act = menu->addAction(label);
        connect(act, &QAction::triggered, this, [this, snippet, selStart, selLen, replaceAll]() {
            insertSnippet(snippet, selStart, selLen, replaceAll);
        });
    };

    QMenu *examplesMenu = _helpMenu->addMenu(tr("Insert Example"));
    addInsert(examplesMenu, tr("DJI Motor Angle (deg):  u16be(0) * 360.0 / 8192.0"),
              QStringLiteral("u16be(0) * 360.0 / 8192.0"), -1, 0, true);
    addInsert(examplesMenu, tr("DJI Motor Speed (rpm):  i16be(2)"),
              QStringLiteral("i16be(2)"), 6, 1, true);
    addInsert(examplesMenu, tr("DJI Motor Current:  i16be(4)"),
              QStringLiteral("i16be(4)"), 6, 1, true);
    addInsert(examplesMenu, tr("IEEE-754 Float32 (bytes 0..3):  f32(0)"),
              QStringLiteral("f32(0)"), 4, 1, true);
    addInsert(examplesMenu, tr("Scaled Signed 16-bit (LE):  i16(0) * 0.1"),
              QStringLiteral("i16(0) * 0.1"), 4, 1, true);
    addInsert(examplesMenu, tr("Status Flag Bit:  bit(0, 0)"),
              QStringLiteral("bit(0, 0)"), 4, 1, true);

    _helpMenu->addSeparator();

    QMenu *fieldsMenu = _helpMenu->addMenu(tr("Typed Fields (bare = LE, be = BE)"));
    addInsert(fieldsMenu, tr("u8(off)  — Unsigned 8-bit"), QStringLiteral("u8(0)"), 3, 1);
    addInsert(fieldsMenu, tr("i8(off)  — Signed 8-bit"), QStringLiteral("i8(0)"), 3, 1);
    addInsert(fieldsMenu, tr("u16(off)  — Unsigned 16-bit (LE)"), QStringLiteral("u16(0)"), 4, 1);
    addInsert(fieldsMenu, tr("u16be(off)  — Unsigned 16-bit (BE)"), QStringLiteral("u16be(0)"), 6, 1);
    addInsert(fieldsMenu, tr("i16(off)  — Signed 16-bit (LE)"), QStringLiteral("i16(0)"), 4, 1);
    addInsert(fieldsMenu, tr("i16be(off)  — Signed 16-bit (BE)"), QStringLiteral("i16be(0)"), 6, 1);
    addInsert(fieldsMenu, tr("u32(off)  — Unsigned 32-bit (LE)"), QStringLiteral("u32(0)"), 4, 1);
    addInsert(fieldsMenu, tr("u32be(off)  — Unsigned 32-bit (BE)"), QStringLiteral("u32be(0)"), 6, 1);
    addInsert(fieldsMenu, tr("i32(off)  — Signed 32-bit (LE)"), QStringLiteral("i32(0)"), 4, 1);
    addInsert(fieldsMenu, tr("i32be(off)  — Signed 32-bit (BE)"), QStringLiteral("i32be(0)"), 6, 1);
    addInsert(fieldsMenu, tr("f32(off)  — Float 32-bit (LE)"), QStringLiteral("f32(0)"), 4, 1);
    addInsert(fieldsMenu, tr("f32be(off)  — Float 32-bit (BE)"), QStringLiteral("f32be(0)"), 6, 1);
    addInsert(fieldsMenu, tr("f64(off)  — Double 64-bit (LE)"), QStringLiteral("f64(0)"), 4, 1);
    addInsert(fieldsMenu, tr("f64be(off)  — Double 64-bit (BE)"), QStringLiteral("f64be(0)"), 6, 1);

    QMenu *bitsMenu = _helpMenu->addMenu(tr("Bytes, Bits & DLC"));
    addInsert(bitsMenu, tr("b[i]  — Raw byte at index 0..63"), QStringLiteral("b[0]"), 2, 1);
    addInsert(bitsMenu, tr("bit(byte, bit)  — Single bit (0..7)"), QStringLiteral("bit(0, 0)"), 4, 1);
    addInsert(bitsMenu, tr("bits(start, len)  — Unsigned bitfield (LE)"), QStringLiteral("bits(0, 8)"), 5, 1);
    addInsert(bitsMenu, tr("sbits(start, len)  — Signed bitfield (LE)"), QStringLiteral("sbits(0, 8)"), 6, 1);
    addInsert(bitsMenu, tr("dlc  — Frame payload length (bytes)"), QStringLiteral("dlc"), -1, 0);

    QMenu *mathMenu = _helpMenu->addMenu(tr("Math & Operators (+ - * / % & | ^ << >>)"));
    addInsert(mathMenu, tr("abs(x)  — Absolute value"), QStringLiteral("abs()"), 4, 0);
    addInsert(mathMenu, tr("min(a, b)  — Minimum"), QStringLiteral("min(, )"), 4, 0);
    addInsert(mathMenu, tr("max(a, b)  — Maximum"), QStringLiteral("max(, )"), 4, 0);
    addInsert(mathMenu, tr("clamp(x, lo, hi)  — Clamp to range"), QStringLiteral("clamp(, , )"), 6, 0);
    addInsert(mathMenu, tr("rad2deg(x)  — Radians to degrees"), QStringLiteral("rad2deg()"), 8, 0);
    addInsert(mathMenu, tr("deg2rad(x)  — Degrees to radians"), QStringLiteral("deg2rad()"), 8, 0);
    addInsert(mathMenu, tr("pi  — 3.14159..."), QStringLiteral("pi"), -1, 0);
}

void CanExpressionHelper::retranslateUi()
{
    if (_helpBtn) {
        _helpBtn->setToolTip(tr("Expression syntax reference & quick templates"));
    }
    for (QToolButton *btn : _chipButtons) {
        const QByteArray key = btn->property("exprTipKey").toString().toLatin1();
        if (!key.isEmpty()) {
            btn->setToolTip(tr(key.constData()));
        }
    }
    if (_helpMenu) {
        rebuildHelpMenu();
    }
}

void CanExpressionHelper::applyTheme()
{
    const ThemeColors &tc = ThemeManager::instance().colors();

    const QString chipCss = QStringLiteral(
        "QToolButton {"
        "  background-color: %1;"
        "  color: %2;"
        "  border: 1px solid %3;"
        "  border-radius: 4px;"
        "  padding: 2px 2px;"
        "}"
        "QToolButton:hover {"
        "  background-color: %4;"
        "  border-color: %5;"
        "  color: %2;"
        "}"
        "QToolButton:pressed {"
        "  background-color: %5;"
        "  color: %6;"
        "}")
        .arg(tc.panel.name(), tc.text.name(), tc.border.name(),
             tc.accentSoft.name(), tc.accent.name(), tc.onAccent.name());

    for (QToolButton *btn : _chipButtons) {
        btn->setStyleSheet(chipCss);
    }

    if (_helpBtn) {
        _helpBtn->setStyleSheet(
            QStringLiteral(
                "QToolButton {"
                "  background-color: %1;"
                "  color: %2;"
                "  border: 1px solid %3;"
                "  border-radius: 4px;"
                "  font-weight: 600;"
                "}"
                "QToolButton:hover {"
                "  background-color: %4;"
                "  border-color: %5;"
                "  color: %5;"
                "}")
                .arg(tc.panel.name(), tc.inkMuted.name(), tc.borderStrong.name(),
                     tc.accentSoft.name(), tc.accent.name()));
    }
}
