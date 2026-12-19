// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. Fit floating docks to complete stream rows.
#pragma once
#include <QDockWidget>
#include <QEvent>
#include <QLayout>
#include <QScreen>
#include <QScrollArea>
#include <QTimer>

namespace cbm
{
class StreamScrollArea : public QScrollArea
{
public:
	explicit StreamScrollArea(QWidget *content)
	{
		content->layout()->setSizeConstraint(QLayout::SetMinimumSize);
		setWidget(content);
		setWidgetResizable(true);
		setFrameShape(QFrame::NoFrame);
		setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
		setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	}

	QSize sizeHint() const override
	{
		const auto available = screen()->availableGeometry();
		const auto content = contentSize();
		return {qMin(qRound(available.width() * 0.65), qMax(420, content.width() + 16)),
			qMin(available.height(), content.height() + 80)};
	}

protected:
	void showEvent(QShowEvent *event) override
	{
		QScrollArea::showEvent(event);
		// Start from the geometry restored by OBS, including after docking or undocking.
		previousContent = contentSize().height();
		appliedHeight = -1;
	}

	bool eventFilter(QObject *object, QEvent *event) override
	{
		if (object == widget() && event->type() == QEvent::LayoutRequest && !pending) {
			// A settings save rebuilds all rows. Measure once after the new widgets become visible.
			pending = true;
			QTimer::singleShot(0, this, [this] {
				pending = false;
				fitFloatingDock();
			});
			updateGeometry();
		}
		return QScrollArea::eventFilter(object, event);
	}

private:
	QSize contentSize() const
	{
		return widget()->sizeHint().expandedTo(widget()->minimumSizeHint());
	}

	void fitFloatingDock()
	{
		const int content = contentSize().height();
		const int delta = content - previousContent;
		previousContent = content;
		auto dock = qobject_cast<QDockWidget *>(window());
		if (!dock || !dock->isFloating() || !isVisible() || dock->isMaximized() || dock->isFullScreen()) {
			appliedHeight = -1;
			return;
		}
		if (!delta)
			return;

		// Keep manual headroom and remember overflow so removal reverses each complete row plus spacing.
		if (dock->height() != appliedHeight)
			preferredHeight = dock->height();
		preferredHeight += delta;
		const int footerAndTitle = dock->height() - viewport()->height();
		const int needed = qMax(preferredHeight, content + footerAndTitle);
		const QRect available = dock->screen()->availableGeometry();
		const int frame = dock->frameGeometry().height() - dock->height();
		const int height = qMax(dock->minimumHeight(), qMin(needed, available.height() - frame));
		const int top = qMax(available.top(), qMin(dock->frameGeometry().top(), available.bottom() + 1 - height - frame));
		if (top != dock->frameGeometry().top())
			dock->move(dock->pos().x(), top);
		dock->resize(dock->width(), height);
		appliedHeight = dock->height();
	}

	bool pending = false;
	int previousContent = 0;
	int preferredHeight = 0;
	int appliedHeight = -1;
};
} // namespace cbm
