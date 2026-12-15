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

#pragma once

#include <QObject>
#include <QPointer>
#include <QVector>

class QCompleter;
class QLineEdit;
class QMenu;
class QToolButton;
class QWidget;

/// Reusable syntax quick-hints, `?` reference/template menu, and word-aware
/// autocomplete for single-frame CAN expression inputs (GraphWindow &
/// TriggerCaptureDialog).
class CanExpressionHelper : public QObject
{
    Q_OBJECT

public:
    explicit CanExpressionHelper(QLineEdit *edit, QWidget *parent = nullptr);

    QToolButton *helpButton() const { return _helpBtn; }
    QWidget *quickBar() const { return _quickBar; }

    void retranslateUi();
    void applyTheme();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onTextEdited(const QString &text);
    void onCompletionActivated(const QString &completion);
    void onHelpButtonClicked();

private:
    struct QuickChipSpec {
        const char *label;
        const char *snippet;
        int selectStart; // offset inside snippet to select (e.g. placeholder '0')
        int selectLen;
        const char *tipEn;
    };

    void insertSnippet(const QString &snippet, int selectStart, int selectLen, bool replaceAll = false);
    void rebuildHelpMenu();
    QString currentTokenPrefix(int *tokenStartOut = nullptr) const;

    QPointer<QLineEdit> _edit;
    QToolButton *_helpBtn = nullptr;
    QWidget *_quickBar = nullptr;
    QVector<QToolButton *> _chipButtons;
    QMenu *_helpMenu = nullptr;
    QCompleter *_completer = nullptr;
};
