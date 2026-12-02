#include "apphelpers.h"

#include <QApplication>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QSvgRenderer>

namespace AppHelpers
{

    QIcon recoloredSvgIcon(const QString &resourcePath, const QColor &color)
    {
        QSvgRenderer renderer(resourcePath);
        if (!renderer.isValid())
            return QIcon();

        QIcon icon;
        for (const int sz : {16, 18, 22, 24, 32})
        {
            QPixmap glyph(sz, sz);
            glyph.fill(Qt::transparent);
            QPainter gp(&glyph);
            renderer.render(&gp);
            gp.end();

            QPixmap colored(sz, sz);
            colored.fill(Qt::transparent);
            QPainter cp(&colored);
            cp.drawPixmap(0, 0, glyph);
            cp.setCompositionMode(QPainter::CompositionMode_SourceIn);
            cp.fillRect(colored.rect(), color);
            cp.end();

            icon.addPixmap(colored);
        }
        return icon;
    }

    QIcon themedIcon(const QString &themeName, const QString &fallbackResourcePath)
    {
        const QColor color = QApplication::palette().color(QPalette::WindowText);
        return QIcon::fromTheme(themeName, recoloredSvgIcon(fallbackResourcePath, color));
    }

}
