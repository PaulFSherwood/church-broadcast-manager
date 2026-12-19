// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. Local schedule editor.
#pragma once
#include "schedule.hpp"
#include <QWidget>

class QTreeWidget;
class QTabBar;
class QLabel;
class QPushButton;

namespace cbm
{
class SchedulePage : public QWidget
{
      public:
	explicit SchedulePage(QWidget *parent = nullptr);
	void setProfile(obs_data_t *draft);
	bool confirmStreamChange(obs_data_t *row, bool removing);
	bool changed() const { return dirty; }

      protected:
	void showEvent(QShowEvent *event) override;

      private:
	void refresh();
	void modify(bool adding, bool cancel);
	obs_data_t *profile = nullptr; // Owned by the enclosing settings draft.
	QTabBar *tabs;
	QTreeWidget *list;
	QLabel *message;
	QPushButton *add;
	QPushButton *edit;
	QPushButton *remove;
	bool dirty = false;
};
} // namespace cbm
