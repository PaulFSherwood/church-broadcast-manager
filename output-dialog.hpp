// Modified by the Church Broadcast Manager project on 2026-12-18. Use independent Qt class identifiers.
// Modified by the Church Broadcast Manager project on 2026-12-18. Restrict destination editing to reviewed RTMPS routes.
#pragma once

#include <QDialog>
#include <QStringList>

class CbmOutputDialog : public QDialog {
	Q_OBJECT

public:
	CbmOutputDialog(QDialog *parent, QStringList otherNames);
	CbmOutputDialog(QDialog *parent, QString name, QString server, QString key, QStringList otherNames);

	QString outputName;
	QString outputServer;
	QString outputKey;

private:
	void buildForm(bool editing, const QStringList &otherNames);
};
