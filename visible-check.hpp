// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. Keep indicators legible across OBS themes.
#pragma once
#include <QCheckBox>
#include <QPainter>
#include <QStyleOptionButton>
#include <QStyle>

namespace cbm
{
inline void paintCheck(QPainter &painter, QRect bounds, QColor background, bool checked)
{
	painter.save();
	painter.setRenderHint(QPainter::Antialiasing);
	const QColor ink = background.lightness() < 128 ? Qt::white : Qt::black;
	const QColor paper = ink == Qt::white ? Qt::black : Qt::white;
	const int size = qMin(bounds.width(), bounds.height());
	QRect square(0, 0, size, size);
	square.moveCenter(bounds.center());
	painter.translate(square.topLeft());
	painter.scale(size / 20., size / 20.);
	painter.setPen(QPen(ink, 2));
	painter.setBrush(checked ? ink : paper);
	painter.drawRoundedRect(QRectF(1, 1, 18, 18), 3, 3);
	if (checked) {
		painter.setPen(QPen(paper, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		painter.drawPolyline(QPolygonF{{4, 10}, {8, 14}, {16, 6}});
	}
	painter.restore();
}

class VisibleCheckBox : public QCheckBox
{
public:
	explicit VisibleCheckBox(const QString &text) : QCheckBox(text)
	{
		setStyleSheet("QCheckBox::indicator { width: 18px; height: 18px; }");
	}

protected:
	void paintEvent(QPaintEvent *event) override
	{
		QCheckBox::paintEvent(event);
		QStyleOptionButton option;
		initStyleOption(&option);
		QPainter painter(this);
		if (!isEnabled())
			painter.setOpacity(0.55);
		paintCheck(painter, style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, this),
			   palette().color(QPalette::Window), isChecked());
	}
};
} // namespace cbm
