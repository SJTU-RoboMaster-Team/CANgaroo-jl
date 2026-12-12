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

#include <QDialog>
#include <QVector>

class QListWidget;
class QTextBrowser;
class QUrl;

/// Non-modal built-in User Guide dialog accessible from Help -> User Guide (F1).
class HelpDialog : public QDialog
{
    Q_OBJECT

public:
    explicit HelpDialog(QWidget *parent = nullptr);

    void selectTopic(int index);
    void retranslateUi();

protected:
    void changeEvent(QEvent *event) override;

private slots:
    void onTopicChanged(int row);
    void onAnchorClicked(const QUrl &url);

private:
    struct Topic
    {
        QString title;
        QString markdown;
    };

    void rebuildTopics();
    void applyDocumentStyle();

    QListWidget *_topicList = nullptr;
    QTextBrowser *_viewer = nullptr;
    QVector<Topic> _topics;
};
